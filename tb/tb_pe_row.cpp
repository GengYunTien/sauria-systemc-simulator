#include <systemc.h>
#include "types.h"
#include "pe_row.h"
#include <iostream>
#include <cmath>

static int pass_count = 0;
static int fail_count = 0;

static void check(const char* label, fp16_t got, fp16_t expected) {
    bool ok = std::fabs(got - expected) <= CMP_EPS;
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << label;
    if (!ok) std::cout << "  expected=" << expected << "  got=" << got;
    std::cout << "\n";
    ok ? ++pass_count : ++fail_count;
}

SC_MODULE(TB) {
    sc_clock             clk;
    sc_signal<bool>      rst_n;
    sc_signal<fp16_t>    act_in;
    sc_signal<fp16_t>    act_out;
    sc_vector<sc_signal<fp16_t>> wgt_in;
    sc_vector<sc_signal<fp16_t>> wgt_out;
    sc_vector<sc_signal<bool>>   ctx_in;
    sc_vector<sc_signal<bool>>   ctx_out;
    sc_signal<fp16_t>    scan_in;
    sc_signal<fp16_t>    scan_out;
    sc_signal<bool>      pipe_en;
    sc_signal<bool>      scan_en;

    PE_ROW dut;

    SC_CTOR(TB)
        : clk    ("clk", 10, SC_NS),
          rst_n  ("rst_n"),
          act_in ("act_in"),  act_out("act_out"),
          wgt_in ("wgt_in",  SA_X), wgt_out("wgt_out", SA_X),
          ctx_in ("ctx_in",  SA_X), ctx_out("ctx_out", SA_X),
          scan_in("scan_in"), scan_out("scan_out"),
          pipe_en("pipe_en"), scan_en("scan_en"),
          dut    ("dut")
    {
        dut.clk    (clk);     dut.rst_n  (rst_n);
        dut.act_in (act_in);  dut.act_out(act_out);
        dut.scan_in(scan_in); dut.scan_out(scan_out);
        dut.pipe_en(pipe_en); dut.scan_en(scan_en);
        for (int i = 0; i < SA_X; ++i) {
            dut.wgt_in[i] (wgt_in[i]);
            dut.wgt_out[i](wgt_out[i]);
            dut.ctx_in[i] (ctx_in[i]);
            dut.ctx_out[i](ctx_out[i]);
        }
        SC_THREAD(run);
        sensitive << clk.posedge_event();
    }

    void tick(int n = 1) {
        for (int i = 0; i < n; ++i) {
            wait(clk.posedge_event());
            wait(SC_ZERO_TIME);  // yield so SC_CTHREADs run first and their writes propagate
        }
    }

    void do_reset() {
        rst_n.write(false);
        act_in.write(0.0f);
        for (int i = 0; i < SA_X; ++i) {
            wgt_in[i].write(0.0f);
            ctx_in[i].write(false);
        }
        scan_in.write(0.0f);
        pipe_en.write(true);
        scan_en.write(false);
        tick(2);
        rst_n.write(true);
        tick();
    }

    void run() {
        do_reset();

        // T1: Activation propagates left→right, latency = SA_X cycles
        act_in.write(5.0f);
        tick(SA_X);
        check("T1 act propagates through SA_X PEs (act_out)", act_out.read(), 5.0f);
        act_in.write(0.0f);
        tick();

        // T2: PE[0] accumulates its wgt; result readable via scan_out
        // PE[0] reads act_in directly (no pipeline delay).
        wgt_in[0].write(3.0f);
        act_in.write(2.0f);
        tick(2);                   // P1,P2: PE[0] MACs → acc = 6+6 = 12
        act_in.write(0.0f);        // act_in=0 seen by PE[0] at next posedge (no delay)
        ctx_in[0].write(true);
        tick();                    // P3: PE[0] reads act_in=0 → no extra MAC; ctx_switch → reserve=12
        ctx_in[0].write(false);
        tick();                    // P4: PE[0].scan_out.write(reserve=12)
        check("T2 PE[0] accumulation via scan_out", scan_out.read(), 12.0f);
        wgt_in[0].write(0.0f);

        // T3: PE[1] accumulates independently; value shifted out via scan chain.
        // PE[1] reads act through act_sig[0], which has 1 cycle of pipeline delay.
        // To get exactly 2 MACs in PE[1], clear act_in BEFORE the last MAC tick so
        // that act_sig[0] carries the last '1' (from P2 delta) but nothing after.
        do_reset();
        wgt_in[1].write(7.0f);
        act_in.write(1.0f);
        tick(2);               // P1: act→PE[0]; P2: act→PE[1] (1st MAC, acc=7)
        act_in.write(0.0f);    // stop feeding act — PE[0] will drain 0 from next posedge
        tick(1);               // P3: PE[1] reads act_sig[0]=1 (P2 residual) → 2nd MAC (acc=14)
                               //     PE[0] reads act_in=0 → act_sig[0]=0 after this delta
        ctx_in[1].write(true);
        tick();                // P4: PE[1] reads act_sig[0]=0 → no extra MAC; ctx_switch (acc=14→reserve)
        ctx_in[1].write(false);
        tick();                // P5: PE[1].scan_out.write(reserve=14) → scan_sig[0]=14
        scan_en.write(true);
        tick();                // P6: PE[0] reads scan_sig[0]=14 → reserve=14
        scan_en.write(false);
        tick();                // P7: PE[0].scan_out.write(reserve=14) → scan_out=14
        check("T3 PE[1] independent accumulation (scan shift)", scan_out.read(), 14.0f);
        wgt_in[1].write(0.0f);

        // T4: Scan chain direction — scan_in enters from right (PE[SA_X-1])
        do_reset();
        scan_en.write(true);
        scan_in.write(99.0f);
        tick(2 * SA_X);            // 32 cycles for SA_X=16: 99 traverses right→left
        scan_in.write(0.0f);
        scan_en.write(false);
        tick();                    // scan_out ← PE[0].reserve = 99
        check("T4 scan_in reaches PE[0] via right→left chain", scan_out.read(), 99.0f);

        std::cout << "\n--- Results: " << pass_count << " passed, "
                  << fail_count << " failed ---\n";
        std::cout << (fail_count == 0 ? "ALL TESTS PASSED\n" : "SOME TESTS FAILED\n");
        sc_stop();
    }
};

int sc_main(int, char*[]) {
    TB tb{"tb"};
    sc_start();
    return fail_count > 0 ? 1 : 0;
}
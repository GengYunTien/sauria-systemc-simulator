#include <systemc.h>
#include "types.h"
#include "sa_array.h"
#include <iostream>
#include <cmath>
#include <cstdio>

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
    sc_clock  clk;
    sc_signal<bool>  rst_n, pipe_en, scan_en;
    sc_vector<sc_signal<fp16_t>> act_in, act_out;
    sc_vector<sc_signal<fp16_t>> wgt_in,  wgt_out;
    sc_vector<sc_signal<bool>>   ctx_in,  ctx_out;
    sc_vector<sc_signal<fp16_t>> scan_in, scan_out;

    SA_ARRAY dut;

    SC_CTOR(TB)
        : clk("clk", 10, SC_NS),
          rst_n("rst_n"), pipe_en("pipe_en"), scan_en("scan_en"),
          act_in ("act_in",  SA_Y), act_out("act_out", SA_Y),
          wgt_in ("wgt_in",  SA_Y * SA_X), wgt_out("wgt_out", SA_Y * SA_X),
          ctx_in ("ctx_in",  SA_Y * SA_X), ctx_out("ctx_out", SA_Y * SA_X),
          scan_in("scan_in", SA_Y), scan_out("scan_out", SA_Y),
          dut("dut")
    {
        dut.clk(clk); dut.rst_n(rst_n);
        dut.pipe_en(pipe_en); dut.scan_en(scan_en);
        for (int r = 0; r < SA_Y; ++r) {
            dut.act_in[r](act_in[r]); dut.act_out[r](act_out[r]);
            dut.scan_in[r](scan_in[r]); dut.scan_out[r](scan_out[r]);
        }
        for (int i = 0; i < SA_Y * SA_X; ++i) {
            dut.wgt_in[i](wgt_in[i]); dut.wgt_out[i](wgt_out[i]);
            dut.ctx_in[i](ctx_in[i]); dut.ctx_out[i](ctx_out[i]);
        }
        SC_THREAD(run);
        sensitive << clk.posedge_event();
    }

    void tick(int n = 1) {
        for (int i = 0; i < n; ++i) {
            wait(clk.posedge_event());
            wait(SC_ZERO_TIME);
        }
    }

    void do_reset() {
        rst_n.write(false); pipe_en.write(true); scan_en.write(false);
        for (int r = 0; r < SA_Y; ++r) { act_in[r].write(0); scan_in[r].write(0); }
        for (int i = 0; i < SA_Y * SA_X; ++i) { wgt_in[i].write(0); ctx_in[i].write(false); }
        tick(2); rst_n.write(true); tick();
    }

    void run() {
        do_reset();

        // ── GEMM: wgt[r][c] = c+1 (uniform across rows), act = 1, K = 2 ──
        //
        // Pipeline delay skews accumulation naturally:
        //   PE[c] receives act at cycle c+1, accumulates K=2 times.
        //   Expected: acc[r][c] = K * (c+1) = 2*(c+1)  for all r.
        //
        // Timing: tick(2) with act=1, then act=0, then tick(SA_X-1) to drain.

        for (int r = 0; r < SA_Y; ++r)
            for (int c = 0; c < SA_X; ++c)
                wgt_in[r * SA_X + c].write(fp16_t(c + 1));

        for (int r = 0; r < SA_Y; ++r) act_in[r].write(1.0f);
        tick(2);                                   // K = 2 input cycles

        for (int r = 0; r < SA_Y; ++r) act_in[r].write(0.0f);
        tick(SA_X - 1);                            // drain pipeline to PE[SA_X-1]

        // ctx_switch every PE simultaneously → reserves get accumulated values
        for (int i = 0; i < SA_Y * SA_X; ++i) ctx_in[i].write(true);
        tick();
        for (int i = 0; i < SA_Y * SA_X; ++i) ctx_in[i].write(false);
        tick();  // PE[*][0].scan_out now reflects reserve = 2*(0+1) = 2

        // Read SA_X values per row via scan chain (2 cycles per hop, right→left)
        for (int c = 0; c < SA_X; ++c) {
            fp16_t expected = fp16_t(2 * (c + 1));
            for (int r = 0; r < SA_Y; ++r) {
                char label[80];
                std::snprintf(label, sizeof(label),
                              "GEMM PE[row=%d][col=%d] acc", r, c);
                check(label, scan_out[r].read(), expected);
            }
            if (c < SA_X - 1) {
                scan_en.write(true);
                tick(2);            // shift next column's value to scan_out
            }
        }
        scan_en.write(false);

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
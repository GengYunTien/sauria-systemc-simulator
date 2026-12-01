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
    sc_signal<bool>  rst_n;
    sc_signal<bool>  pipe_en;
    sc_signal<bool>  scan_en;

    sc_vector<sc_signal<fp16_t>> act_in;
    sc_vector<sc_signal<fp16_t>> act_out;
    sc_vector<sc_signal<fp16_t>> wgt_in;
    sc_vector<sc_signal<fp16_t>> wgt_out;
    sc_vector<sc_signal<bool>>   ctx_in;
    sc_vector<sc_signal<bool>>   ctx_out;
    sc_vector<sc_signal<fp16_t>> scan_in;
    sc_vector<sc_signal<fp16_t>> scan_out;

    SA_ARRAY dut;

    SC_CTOR(TB)
        : clk    ("clk", 10, SC_NS),
          rst_n  ("rst_n"),
          pipe_en("pipe_en"),
          scan_en("scan_en"),
          act_in ("act_in",  SA_Y),
          act_out("act_out", SA_Y),
          wgt_in ("wgt_in",  SA_Y * SA_X),
          wgt_out("wgt_out", SA_Y * SA_X),
          ctx_in ("ctx_in",  SA_Y * SA_X),
          ctx_out("ctx_out", SA_Y * SA_X),
          scan_in("scan_in", SA_Y),
          scan_out("scan_out",SA_Y),
          dut("dut")
    {
        dut.clk    (clk);
        dut.rst_n  (rst_n);
        dut.pipe_en(pipe_en);
        dut.scan_en(scan_en);
        for (int r = 0; r < SA_Y; ++r) {
            dut.act_in[r] (act_in[r]);
            dut.act_out[r](act_out[r]);
            dut.scan_in[r] (scan_in[r]);
            dut.scan_out[r](scan_out[r]);
        }
        for (int i = 0; i < SA_Y * SA_X; ++i) {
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
            wait(SC_ZERO_TIME);
        }
    }

    void do_reset() {
        rst_n.write(false);
        pipe_en.write(true);
        scan_en.write(false);
        for (int r = 0; r < SA_Y; ++r) {
            act_in[r].write(0.0f);
            scan_in[r].write(0.0f);
        }
        for (int i = 0; i < SA_Y * SA_X; ++i) {
            wgt_in[i].write(0.0f);
            ctx_in[i].write(false);
        }
        tick(2);
        rst_n.write(true);
        tick();
    }

    void run() {
        do_reset();

        // ── T1: All SA_Y rows accumulate independently ──────────────────────
        // wgt_in[r][0] = r+1 (only PE[0] in each row has weight)
        // act_in[r] = 1.0 for all rows, 2 cycles
        // Expected: PE[r][0].reserve = 2*(r+1) → scan_out[r] = 2*(r+1)
        for (int r = 0; r < SA_Y; ++r)
            wgt_in[r * SA_X + 0].write(fp16_t(r + 1));
        for (int r = 0; r < SA_Y; ++r)
            act_in[r].write(1.0f);
        tick(2);                                   // 2 MACs per row
        for (int r = 0; r < SA_Y; ++r)
            act_in[r].write(0.0f);
        for (int r = 0; r < SA_Y; ++r)
            ctx_in[r * SA_X + 0].write(true);
        tick();                                    // ctx_switch all rows
        for (int r = 0; r < SA_Y; ++r)
            ctx_in[r * SA_X + 0].write(false);
        tick();                                    // scan_out ← reserve
        for (int r = 0; r < SA_Y; ++r) {
            char label[64];
            std::snprintf(label, sizeof(label),
                          "T1 row[%d] PE[0] acc (expected=%d)", r, 2*(r+1));
            check(label, scan_out[r].read(), fp16_t(2 * (r + 1)));
        }
        for (int i = 0; i < SA_Y * SA_X; ++i) wgt_in[i].write(0.0f);

        // ── T2: Act propagates across all SA_X columns in row 0 ─────────────
        // Same logic as T1 of tb_pe_row, now on a full SA_ARRAY row.
        do_reset();
        act_in[0].write(3.0f);
        tick(SA_X);
        check("T2 act propagates SA_X PEs in row[0]", act_out[0].read(), 3.0f);
        act_in[0].write(0.0f);
        tick();

        // ── T3: Scan chain loads a value into each row simultaneously ────────
        // scan_in[r] = (r+1)*10; after 2*SA_X cycles the value reaches PE[0]
        // of each row; scan_out[r] should equal (r+1)*10
        do_reset();
        scan_en.write(true);
        for (int r = 0; r < SA_Y; ++r)
            scan_in[r].write(fp16_t((r + 1) * 10));
        tick(2 * SA_X);
        for (int r = 0; r < SA_Y; ++r)
            scan_in[r].write(0.0f);
        scan_en.write(false);
        tick();
        for (int r = 0; r < SA_Y; ++r) {
            char label[64];
            std::snprintf(label, sizeof(label),
                          "T3 scan_in reaches PE[0] in row[%d] (expected=%d)",
                          r, (r+1)*10);
            check(label, scan_out[r].read(), fp16_t((r + 1) * 10));
        }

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
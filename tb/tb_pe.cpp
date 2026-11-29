// tb/tb_pe.cpp
// testbench: verifies all state transitions of a single PE
#include <systemc.h>
#include <cmath>
#include <iostream>
#include <string>
#include "pe.h"

SC_MODULE(TB_PE) {
    sc_in<bool> clk;

    // DUT connections
    sc_signal<bool>   rst_n   {"rst_n"};
    sc_signal<bool>   pipe_en {"pipe_en"};
    sc_signal<bool>   scan_en {"scan_en"};
    sc_signal<bool>   ctx_in  {"ctx_in"};
    sc_signal<bool>   ctx_out {"ctx_out"};
    sc_signal<fp16_t> act_in  {"act_in"};
    sc_signal<fp16_t> act_out {"act_out"};
    sc_signal<fp16_t> wgt_in  {"wgt_in"};
    sc_signal<fp16_t> wgt_out {"wgt_out"};
    sc_signal<fp16_t> scan_in {"scan_in"};
    sc_signal<fp16_t> scan_out{"scan_out"};

    PE  dut{"dut"};
    int errors = 0;

    // Helper: float comparison
    void check(const std::string& label, float got, float expected) {
        if (std::fabs(got - expected) > CMP_EPS) {
            std::cerr << "[FAIL] " << label
                      << "  got=" << got
                      << "  expected=" << expected << "\n";
            ++errors;
        } else {
            std::cout << "[PASS] " << label << "\n";
        }
    }

    // Helper: bool comparison
    void check(const std::string& label, bool got, bool expected) {
        if (got != expected) {
            std::cerr << "[FAIL] " << label
                      << "  got=" << got
                      << "  expected=" << expected << "\n";
            ++errors;
        } else {
            std::cout << "[PASS] " << label << "\n";
        }
    }

    // Drive all PE inputs for one cycle, then wait for the next posedge.
    // TB writes at posedge T; due to sc_signal delta semantics, PE reads at
    // posedge T+1.  wait(SC_ZERO_TIME) lets PE's output signals settle before
    // the caller reads them.
    // 'sin_' avoids collision with std::sin.
    void drive(float act, float wgt,
               bool  ctx  = false,
               bool  pen  = true,
               bool  sen  = false,
               float sin_ = 0.0f) {
        act_in.write(act);
        wgt_in.write(wgt);
        ctx_in.write(ctx);
        pipe_en.write(pen);
        scan_en.write(sen);
        scan_in.write(sin_);
        wait();
        wait(SC_ZERO_TIME);
    }

    void tb_proc();

    SC_CTOR(TB_PE) {
        dut.clk    (clk);
        dut.rst_n  (rst_n);
        dut.pipe_en(pipe_en);
        dut.scan_en(scan_en);
        dut.ctx_in (ctx_in);  dut.ctx_out(ctx_out);
        dut.act_in (act_in);  dut.act_out(act_out);
        dut.wgt_in (wgt_in);  dut.wgt_out(wgt_out);
        dut.scan_in(scan_in); dut.scan_out(scan_out);

        SC_THREAD(tb_proc);
        sensitive << clk.pos();
    }
};

void TB_PE::tb_proc() {
    // Reset
    rst_n.write(false);
    pipe_en.write(false);
    scan_en.write(false);
    ctx_in.write(false);
    act_in.write(0.0f);
    wgt_in.write(0.0f);
    scan_in.write(0.0f);
    wait(); wait();
    rst_n.write(true);
    wait();

    // Test 1: basic MAC accumulation, context switch, and scan read-out.
    // drive(1,7) -> acc=7; drive(2,4) -> acc=15;
    // drive(3,1,ctx) -> acc=18, swap: reserve<-18, acc<-0
    // scan -> scan_out=18
    std::cout << "\n=== Test 1: Basic MAC + ctx_switch + scan ===\n";
    drive(1.0f, 7.0f);
    check("T1 act_out",   act_out.read(), 1.0f);
    drive(2.0f, 4.0f);
    check("T2 act_out",   act_out.read(), 2.0f);
    drive(3.0f, 1.0f, /*ctx=*/true);
    check("T3 act_out",   act_out.read(), 3.0f);
    check("T3 ctx_out",   ctx_out.read(), true);
    drive(0.0f, 0.0f, false, true, /*scan=*/true);
    check("T1 scan_out",  scan_out.read(), 18.0f);

    // Test 2: preload via scan_in.
    // Inject 5.0 into reserve_reg while stalled, then ctx_switch to make it
    // the accumulator base.  Accumulate 2*3=6 -> total 11; scan -> 11.
    std::cout << "\n=== Test 2: Preload via scan_in ===\n";
    // State: acc=0, reserve_reg=0
    drive(0.0f, 0.0f, false, /*pen=*/false, /*sen=*/true, /*sin=*/5.0f);
    drive(0.0f, 0.0f, /*ctx=*/true);
    drive(2.0f, 3.0f);
    drive(0.0f, 0.0f, /*ctx=*/true);
    drive(0.0f, 0.0f, false, true, true);
    check("T2 scan_out",  scan_out.read(), 11.0f);

    // Test 3: pipe_en stall freezes the accumulator.
    // acc=9, stall 3 cycles, acc+=1=10; scan -> 10.
    std::cout << "\n=== Test 3: pipe_en stall ===\n";
    // State: acc=0
    drive(3.0f, 3.0f);
    drive(0.0f, 0.0f, false, /*pen=*/false);
    drive(0.0f, 0.0f, false, false);
    drive(0.0f, 0.0f, false, false);
    drive(1.0f, 1.0f);
    drive(0.0f, 0.0f, /*ctx=*/true);
    drive(0.0f, 0.0f, false, true, true);
    check("T3 scan_out",  scan_out.read(), 10.0f);

    // Test 4: scan_en works regardless of pipe_en.
    // acc=5, ctx_switch, then read out while stalled.
    std::cout << "\n=== Test 4: scan_en independent of pipe_en ===\n";
    drive(5.0f, 1.0f);
    drive(0.0f, 0.0f, /*ctx=*/true);
    drive(0.0f, 0.0f, false, /*pen=*/false, /*sen=*/true);
    check("T4 scan_out",  scan_out.read(), 5.0f);

    // Test 5: zero gating preserves an existing accumulator value.
    // Build acc=10, then present zero operands; acc must remain 10.
    std::cout << "\n=== Test 5: Zero gating ===\n";
    drive(2.0f, 5.0f);
    drive(0.0f, 5.0f); // act=0 -> gated
    drive(5.0f, 0.0f); // wgt=0 -> gated
    drive(0.0f, 0.0f, /*ctx=*/true);
    drive(0.0f, 0.0f, false, true, true);
    check("T5 scan_out",  scan_out.read(), 10.0f);

    // Summary
    std::cout << "\n";
    if (errors == 0)
        std::cout << "[tb_pe] ALL TESTS PASSED\n";
    else
        std::cout << "[tb_pe] FAILED: " << errors << " check(s)\n";

    sc_stop();
}

int sc_main(int argc, char* argv[]) {
    sc_clock clk("clk", 10, SC_NS);

    TB_PE tb("tb");
    tb.clk(clk);

    sc_start();
    return tb.errors;
}
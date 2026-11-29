#pragma once
#include <systemc.h>
#include "types.h"

SC_MODULE(PE) {
    // Clock & Reset
    sc_in<bool> clk;
    sc_in<bool> rst_n;

    // Dataflow ports
    // activation
    sc_in<fp16_t>  act_in;
    sc_out<fp16_t> act_out;
    // weight
    sc_in<fp16_t>  wgt_in;
    sc_out<fp16_t> wgt_out;

    // Context switch (propagates downward in sync with weights)
    sc_in<bool> ctx_in; // triggers accumulator <-> reserve_reg swap
    sc_out<bool> ctx_out;

    // Global broadcast control (non-pipelined, direct broadcast)
    sc_in<bool> pipe_en;   // global stall when low
    sc_in<bool> scan_en;   // scan-chain read/preload, independent of pipe_en

    // Shift-chain (from right to left)
    sc_in<fp16_t>  scan_in;   // preload value enters from the right
    sc_out<fp16_t> scan_out;  // completed result exits to the left

    SC_CTOR(PE) {
        SC_CTHREAD(proc, clk.pos());
        async_reset_signal_is(rst_n, false);
    }

private:
    void proc();
};
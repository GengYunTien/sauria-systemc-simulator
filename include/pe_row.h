#pragma once
#include <systemc.h>
#include "types.h"
#include "pe.h"

SC_MODULE(PE_ROW) {
    sc_in<bool>  clk;
    sc_in<bool>  rst_n;

    // Activation: single input from left, single output to right
    sc_in<fp16_t>  act_in;
    sc_out<fp16_t> act_out;

    // Weight: one per column, from top; propagates down
    sc_vector<sc_in<fp16_t>>  wgt_in;
    sc_vector<sc_out<fp16_t>> wgt_out;

    // Context switch: one per column, from top; propagates down
    sc_vector<sc_in<bool>>  ctx_in;
    sc_vector<sc_out<bool>> ctx_out;

    // Scan chain: enters from rightmost PE, exits from leftmost PE
    sc_in<fp16_t>  scan_in;
    sc_out<fp16_t> scan_out;

    sc_in<bool>  pipe_en;
    sc_in<bool>  scan_en;

    explicit PE_ROW(sc_core::sc_module_name nm);

private:
    sc_vector<PE> pes;
    sc_vector<sc_signal<fp16_t>> act_sig;   // act propagation between adjacent PEs
    sc_vector<sc_signal<fp16_t>> scan_sig;  // scan chain between adjacent PEs
};
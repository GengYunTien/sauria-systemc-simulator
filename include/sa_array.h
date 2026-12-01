#pragma once
#include <systemc.h>
#include "types.h"
#include "pe_row.h"

SC_MODULE(SA_ARRAY) {
    sc_in<bool>  clk;
    sc_in<bool>  rst_n;
    sc_in<bool>  pipe_en;
    sc_in<bool>  scan_en;

    // Per-row activation (skewing done externally by data feeder)
    sc_vector<sc_in<fp16_t>>  act_in;   // [SA_Y]
    sc_vector<sc_out<fp16_t>> act_out;  // [SA_Y]

    // Per-PE weight, indexed [row * SA_X + col]
    sc_vector<sc_in<fp16_t>>  wgt_in;   // [SA_Y * SA_X]
    sc_vector<sc_out<fp16_t>> wgt_out;  // [SA_Y * SA_X]

    // Per-PE context switch, same indexing
    sc_vector<sc_in<bool>>   ctx_in;   // [SA_Y * SA_X]
    sc_vector<sc_out<bool>>  ctx_out;  // [SA_Y * SA_X]

    // Per-row scan chain
    sc_vector<sc_in<fp16_t>>  scan_in;   // [SA_Y]
    sc_vector<sc_out<fp16_t>> scan_out;  // [SA_Y]

    explicit SA_ARRAY(sc_core::sc_module_name nm);

private:
    sc_vector<PE_ROW> rows;
};
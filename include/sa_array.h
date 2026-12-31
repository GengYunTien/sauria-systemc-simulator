#pragma once
// SAURIA systolic array: a SA_Y x SA_X mesh of PEs (docs/pe_rtl_spec.md, sec. 2).
// Mirrors sa_array.sv: all the wiring lives here, the PEs know nothing about
// their neighbours.
//
//   a        : left -> right along a row      (PE[j][0] <- i_a_arr[j])
//   b        : top  -> bottom along a column  (PE[0][i] <- i_b_arr[i])
//   cswitch  : top  -> bottom along a column  (PE[0][i] <- i_cswitch_arr[i])
//   scan     : right -> left along a row      (PE[j][X-1] <- i_c_arr[j],
//                                              o_c_arr[j] = PE[j][0].mac_sc_q)
//
// All indices are RTL indices (element 0 = leftmost / topmost), i.e. the
// order of sa_array.sv, NOT the reversed labels Verilator puts in the VCD.

#include <systemc.h>

#include <memory>
#include <vector>

#include "pe.h"
#include "types.h"

SC_MODULE(SaArray) {
    sc_in<bool> clk;
    sc_in<bool> rstn;
    sc_in<bool> reg_clear;
    sc_in<bool> pipeline_en;
    sc_in<bool> cscan_en;

    sc_in<fp16_t> i_a_arr[SA_Y];      // activations, one per row
    sc_in<fp16_t> i_b_arr[SA_X];      // weights, one per column
    sc_in<fp16_t> i_c_arr[SA_Y];      // scan-chain input (preload), one per row
    sc_in<bool>   i_cswitch_arr[SA_X];// context switch, one per column

    SC_HAS_PROCESS(SaArray);
    explicit SaArray(sc_module_name name);

    PE& pe(int j, int i) { return *pes_[j][i]; }
    const PE& pe(int j, int i) const { return *pes_[j][i]; }

    // o_c_arr[j] of the RTL: a plain wire from PE[j][0].mac_sc_q.
    fp16_t o_c(int j) const { return pes_[j][0]->mac_sc_q.read(); }

private:
    std::vector<std::vector<std::unique_ptr<PE>>> pes_;
};
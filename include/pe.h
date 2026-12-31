#pragma once
// Processing element of the SAURIA systolic array.
// Mirrors sa_processing_element.sv for FP16_8x16 (docs/pe_rtl_spec.md, sec. 3-6).
//
// Modelling rule: one SC_METHOD == the always_ff blocks of the RTL.
// Every register is an sc_signal, so a write becomes visible one delta later.
// That is exactly SystemVerilog non-blocking assignment: all registers update
// from the values they had BEFORE the clock edge, and a neighbouring PE that
// reads this PE's register at the same edge also sees the old value.
//
// Stage 1 scope: everything except the arithmetic. mac_q and the product
// register are NOT modelled yet, so mac_q / mac_sc_q must not be compared.

#include <systemc.h>

#include "types.h"

SC_MODULE(PE) {
    // ---- clock / reset / controls (shared by all PEs) ---------------------
    sc_in<bool> clk;
    sc_in<bool> rstn;         // asynchronous, active low
    sc_in<bool> reg_clear;    // synchronous clear, wins over every enable
    sc_in<bool> pipeline_en;  // global stall: 0 freezes the pipeline
    sc_in<bool> cscan_en;     // scan chain shifts when 1

    // ---- data inputs -------------------------------------------------------
    sc_in<fp16_t> i_a;        // from the left neighbour's a_q (or SA port)
    sc_in<fp16_t> i_b;        // from the upper neighbour's b_q (or SA port)
    sc_in<bool>   i_cswitch;  // from the upper neighbour's cswitch_q (or SA port)
    sc_in<fp16_t> i_c;        // scan chain: from the right neighbour's mac_sc_q

    // ---- registers (public: the neighbours bind to them, tb reads them) ----
    // The RTL outputs are plain wires: o_a = a_q, o_b = b_q,
    // o_cswitch = cswitch_q, o_c = mac_sc_q.
    sc_signal<fp16_t> a_q, b_q;
    sc_signal<bool>   cswitch_q;      // goes to the PE below
    sc_signal<bool>   cswitch_q_ext;  // used by this PE (EXTRA_CSREG = 1)
    sc_signal<bool>   zero_det_q0, zero_det_q1;
    sc_signal<fp16_t> a_zd_q, b_zd_q; // zero-gated operands (ZERO_GATING_MULT = 1)
    sc_signal<fp16_t> mac_q;          // stage 2
    sc_signal<fp16_t> mac_sc_q;       // scan register; = o_c

    SC_HAS_PROCESS(PE);
    explicit PE(sc_module_name name);

private:
    void seq();
    void clear_all();
};
#include "pe.h"

PE::PE(sc_module_name name) : sc_module(name) {
    SC_METHOD(seq);
    // always_ff @(posedge i_clk or negedge i_rstn)
    sensitive << clk.pos() << rstn.neg();
    dont_initialize();
}

// Every register of the PE is reset to 0 (rstn) or cleared to 0 (reg_clear).
void PE::clear_all() {
    a_q.write(0);
    b_q.write(0);
    cswitch_q.write(false);
    cswitch_q_ext.write(false);
    zero_det_q0.write(false);
    zero_det_q1.write(false);
    a_zd_q.write(0);
    b_zd_q.write(0);
    mac_q.write(0);
    mac_sc_q.write(0);
}

void PE::seq() {
    // The method only runs on posedge clk or negedge rstn. In the second case
    // rstn is already 0, so this branch is the asynchronous reset.
    if (!rstn.read()) {
        clear_all();
        return;
    }

    // ---- posedge clk, out of reset -----------------------------------------
    // Synchronous clear has priority over every enable and does not look at
    // pipeline_en (RTL: "if (i_reg_clear) ... else if (pipeline_ff_en) ...").
    if (reg_clear.read()) {
        clear_all();
        return;
    }

    const fp16_t a = i_a.read();
    const fp16_t b = i_b.read();

    // zero_det_neg with i_thres == 0: only the +0 bit pattern counts as zero.
    const bool zero_det_d = fp16_is_zero(a) || fp16_is_zero(b);

    // pipeline_ff_en == i_pipeline_en (i_cell_en is tied to 1 in this design).
    const bool en = pipeline_en.read();

    if (en) {
        // RTL block prop_reg: propagation registers
        a_q.write(a);
        b_q.write(b);
        cswitch_q.write(i_cswitch.read());

        // RTL block prop_reg (EXTRA_CSREG == 1): second copy of cswitch
        cswitch_q_ext.write(i_cswitch.read());

        // RTL block zd_reg0: zero_det_q0 <= zero_det_d
        zero_det_q0.write(zero_det_d);

        // RTL block zd_reg1: zero_det_q1 <= zero_det_q_shim[STAGES_MUL],
        // and with STAGES_MUL == 0 that wire is zero_det_q0. Reading the
        // signal returns the OLD value, so this is a two-stage delay line.
        zero_det_q1.write(zero_det_q0.read());

        // RTL block sil_reg (ZERO_GATING_MULT == 1): when the new operands
        // contain a zero, keep the previous ones (no switching in the mult).
        if (!zero_det_d) {
            a_zd_q.write(a);
            b_zd_q.write(b);
        }
    }

    // RTL blocks sc_reg + acc_reg are deferred to stage 2:
    //   sc_reg_en = (cscan_en | cswitch_q_ext) & pipeline_en
    //   mac_sc_d  = cswitch_q_ext ? mac_q : i_c
    //   mac_sc_q <= mac_sc_d      when sc_reg_en
    //   mac_q    <= mac_d         when acc_read_en   (needs the FMA)
    // mac_sc_q depends on mac_q whenever cswitch_q_ext is 1, so it cannot be
    // checked before the arithmetic exists.
}
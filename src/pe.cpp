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
    prod_q.write(0);
    exp_prod_q.write(0);
    sign_a_q.write(false);
    sign_b_q.write(false);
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

    const bool cs = cswitch_q_ext.read();
    const bool zq1 = zero_det_q1.read();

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

        // FMA intermediate register (INTERMEDIATE_PIPELINE_STAGE == 1):
        // multiplier output of the CURRENT a_zd_q / b_zd_q (old values).
        const fma16::FmaProd p = fma16::fma_mul(a_zd_q.read(), b_zd_q.read());
        prod_q.write(p.product);
        exp_prod_q.write(p.exp_prod);
        sign_a_q.write(p.sign_a);
        sign_b_q.write(p.sign_b);
    }

    // RTL block acc_reg:
    //   acc_read_en = pipeline_ff_en & (cswitch_q_ext | ~zero_det_q1)
    //   mac_q_mux   = cswitch_q_ext ? mac_sc_q : mac_q       (FMA addend)
    //   msel        = zero_det_q1 & cswitch_q_ext            (product forced to 0)
    // (mac_q_zd differs from mac_q_mux only when zero_det_q1 & ~cswitch_q_ext,
    //  and then acc_read_en is 0, so the addend is never used.)
    if (en && (cs || !zq1)) {
        fma16::FmaProd p;
        p.product = prod_q.read();
        p.exp_prod = exp_prod_q.read();
        p.sign_a = sign_a_q.read();
        p.sign_b = sign_b_q.read();
        const fp16_t addend = cs ? mac_sc_q.read() : mac_q.read();
        mac_q.write(fma16::fma_add(p, addend, zq1 && cs));
    }

    // RTL block sc_reg: scan register
    //   sc_reg_en = (cscan_en | cswitch_q_ext) & pipeline_en
    //   mac_sc_d  = cswitch_q_ext ? mac_q : i_c
    if (en && (cscan_en.read() || cs)) {
        mac_sc_q.write(cs ? mac_q.read() : i_c.read());
    }
}
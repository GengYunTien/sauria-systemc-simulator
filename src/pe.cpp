#include "pe.h"

void PE::proc() {
    // Reset state
    fp16_t accumulator = 0.0f;
    fp16_t reserve_reg = 0.0f;
    fp16_t act_reg     = 0.0f;
    fp16_t wgt_reg     = 0.0f;
    bool   ctx_reg     = false;

    act_out.write(0.0f);
    wgt_out.write(0.0f);
    ctx_out.write(false);
    scan_out.write(0.0f);

    wait(); // sync to first active posedge after reset

    while (true) {
        // scan_out always reflects reserve_reg (RTL: assign o_c = mac_sc_q).
        // Written before any update this cycle so the TB reads the pre-update value.
        scan_out.write(reserve_reg);

        if (pipe_en.read()) {
            act_reg = act_in.read();
            wgt_reg = wgt_in.read();
            ctx_reg = ctx_in.read();

            act_out.write(act_reg);
            wgt_out.write(wgt_reg);
            ctx_out.write(ctx_reg);

            // Skip MAC if either operand is zero (zero gating).
            if (act_reg != 0.0f && wgt_reg != 0.0f) {
                accumulator += act_reg * wgt_reg;
            }

            // Context switch: swap after MAC so this cycle's result is captured.
            // ctx_switch takes priority over scan preload
            // (RTL: mac_sc_d = cswitch ? mac_q : i_c).
            if (ctx_reg) {
                fp16_t tmp  = accumulator;
                accumulator = reserve_reg;
                reserve_reg = tmp;
            } else if (scan_en.read()) {
                // Scan preload requires pipe_en=1
                // (RTL: sc_reg_en = (cscan_en | cswitch) & pipeline_en).
                reserve_reg = scan_in.read();
            }
        }

        wait();
    }
}
#include "sa_array.h"

#include <string>

SaArray::SaArray(sc_module_name name) : sc_module(name) {
    pes_.resize(SA_Y);
    for (int j = 0; j < SA_Y; ++j) {
        pes_[j].resize(SA_X);
        for (int i = 0; i < SA_X; ++i) {
            const std::string n = "pe_" + std::to_string(j) + "_" + std::to_string(i);
            pes_[j][i] = std::make_unique<PE>(n.c_str());
        }
    }

    for (int j = 0; j < SA_Y; ++j) {
        for (int i = 0; i < SA_X; ++i) {
            PE& p = *pes_[j][i];

            // Global signals go to every PE.
            p.clk(clk);
            p.rstn(rstn);
            p.reg_clear(reg_clear);
            p.pipeline_en(pipeline_en);
            p.cscan_en(cscan_en);

            // Activation: enters on the left edge, then hops to the right.
            if (i == 0) p.i_a(i_a_arr[j]);
            else        p.i_a(pes_[j][i - 1]->a_q);

            // Weight and context switch: enter on the top edge, then hop down.
            if (j == 0) {
                p.i_b(i_b_arr[i]);
                p.i_cswitch(i_cswitch_arr[i]);
            } else {
                p.i_b(pes_[j - 1][i]->b_q);
                p.i_cswitch(pes_[j - 1][i]->cswitch_q);
            }

            // Scan chain: enters on the right edge, then hops to the left.
            if (i == SA_X - 1) p.i_c(i_c_arr[j]);
            else               p.i_c(pes_[j][i + 1]->mac_sc_q);
        }
    }
}
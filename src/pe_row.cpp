#include "pe_row.h"

PE_ROW::PE_ROW(sc_core::sc_module_name nm)
    : sc_module(nm),
      wgt_in  ("wgt_in",   SA_X),
      wgt_out ("wgt_out",  SA_X),
      ctx_in  ("ctx_in",   SA_X),
      ctx_out ("ctx_out",  SA_X),
      pes     ("pe",       SA_X),
      act_sig ("act_sig",  SA_X - 1),
      scan_sig("scan_sig", SA_X - 1)
{
    for (int i = 0; i < SA_X; ++i) {
        pes[i].clk    (clk);
        pes[i].rst_n  (rst_n);
        pes[i].pipe_en(pipe_en);
        pes[i].scan_en(scan_en);

        pes[i].wgt_in (wgt_in[i]);
        pes[i].wgt_out(wgt_out[i]);
        pes[i].ctx_in (ctx_in[i]);
        pes[i].ctx_out(ctx_out[i]);

        // Activation flows left → right.
        // act_sig[i] carries PE[i].act_out → PE[i+1].act_in.
        if (i == 0)
            pes[i].act_in(act_in);
        else
            pes[i].act_in(act_sig[i - 1]);
        if (i == SA_X - 1)
            pes[i].act_out(act_out);
        else
            pes[i].act_out(act_sig[i]);

        // Scan chain flows right → left.
        // scan_sig[i] carries PE[i+1].scan_out → PE[i].scan_in.
        if (i == SA_X - 1)
            pes[i].scan_in(scan_in);
        else
            pes[i].scan_in(scan_sig[i]);
        if (i == 0)
            pes[i].scan_out(scan_out);
        else
            pes[i].scan_out(scan_sig[i - 1]);
    }
}
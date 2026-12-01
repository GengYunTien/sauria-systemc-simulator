#include "sa_array.h"

SA_ARRAY::SA_ARRAY(sc_core::sc_module_name nm)
    : sc_module(nm),
      act_in  ("act_in",  SA_Y),
      act_out ("act_out", SA_Y),
      wgt_in  ("wgt_in",  SA_Y * SA_X),
      wgt_out ("wgt_out", SA_Y * SA_X),
      ctx_in  ("ctx_in",  SA_Y * SA_X),
      ctx_out ("ctx_out", SA_Y * SA_X),
      scan_in ("scan_in", SA_Y),
      scan_out("scan_out",SA_Y),
      rows    ("row",     SA_Y)
{
    for (int r = 0; r < SA_Y; ++r) {
        rows[r].clk    (clk);
        rows[r].rst_n  (rst_n);
        rows[r].pipe_en(pipe_en);
        rows[r].scan_en(scan_en);
        rows[r].act_in (act_in[r]);
        rows[r].act_out(act_out[r]);
        rows[r].scan_in (scan_in[r]);
        rows[r].scan_out(scan_out[r]);

        for (int c = 0; c < SA_X; ++c) {
            rows[r].wgt_in[c] (wgt_in [r * SA_X + c]);
            rows[r].wgt_out[c](wgt_out[r * SA_X + c]);
            rows[r].ctx_in[c] (ctx_in [r * SA_X + c]);
            rows[r].ctx_out[c](ctx_out[r * SA_X + c]);
        }
    }
}
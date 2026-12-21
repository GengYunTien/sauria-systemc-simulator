#!/usr/bin/env python3
"""Check a trace produced by vcd_to_trace.py against the PE rules in
docs/pe_rtl_spec.md. Its main job is to find out HOW the VCD must be sampled
(before / after the clock edge, same cycle or +-1) and whether the spec's
register-transfer rules hold on real RTL data.

Usage:  python3 tools/check_trace.py trace_t4.npz
"""
import re
import sys

import numpy as np


def load(path):
    z = np.load(path, allow_pickle=False)
    names = [str(n) for n in z["names"]]
    return z["before"].astype(np.int64), z["after"].astype(np.int64), names


def rate(tgt, src, shift, mask):
    """Fraction of cycles where tgt[n] == src[n+shift], restricted to mask."""
    N = len(tgt)
    if shift >= 0:
        t, u, m = tgt[:N - shift], src[shift:], mask[:N - shift]
    else:
        t, u, m = tgt[-shift:], src[:N + shift], mask[-shift:]
    if m.sum() == 0:
        return float("nan"), 0
    return float(np.mean((t == u)[m])), int(m.sum())


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    before, after, names = load(sys.argv[1])
    idx = {n: i for i, n in enumerate(names)}
    N = before.shape[0]

    def B(n):
        return before[:, idx[n]]

    def A(n):
        return after[:, idx[n]]

    pe_ids = [tuple(int(x) for x in re.findall(r"\d+", n.split(":")[0]))
              for n in names if n.endswith(":a_q")]
    Y = max(j for j, _ in pe_ids) + 1
    X = max(i for _, i in pe_ids) + 1
    print("trace: %d cycles, %d signals, array %d x %d (Y x X)" % (N, len(names), Y, X))

    en = (B("port:i_pipeline_en") == 1) & (B("port:i_rstn") == 1) & \
         (B("port:i_reg_clear") == 0)
    print("cycles with pipeline_en=1 and no reset/clear: %d of %d\n" % (en.sum(), N))

    def table(title, tgt, src_b, src_a):
        print(title)
        print("   distinct values in target: %d" % len(np.unique(tgt[en])))
        best = None
        for label, src in (("before", src_b), ("after ", src_a)):
            for s in (-1, 0, 1):
                r, k = rate(tgt, src, s, en)
                flag = ""
                if best is None or (r == r and r > best[0]):
                    best = (r, label, s)
                print("   target[n] == %s[n%+d]   %6.2f%%  (%d cycles)" %
                      (label, s, 100 * r, k))
        print("   -> best: %s, shift %+d (%.2f%%)\n" % (best[1].strip(), best[2], 100 * best[0]))

    # 1. activation / weight first stage
    table("[1] PE[0][0].a_q  vs  i_a_arr[0]", A("pe[0][0]:a_q"),
          B("port:i_a_arr[0]"), A("port:i_a_arr[0]"))
    table("[2] PE[0][0].b_q  vs  i_b_arr[0]", A("pe[0][0]:b_q"),
          B("port:i_b_arr[0]"), A("port:i_b_arr[0]"))

    # 3. propagation along the row / column
    if X > 1:
        table("[3] PE[0][1].a_q  vs  PE[0][0].a_q  (activation hop, left to right)",
              A("pe[0][1]:a_q"), B("pe[0][0]:a_q"), A("pe[0][0]:a_q"))
    if Y > 1:
        table("[4] PE[1][0].b_q  vs  PE[0][0].b_q  (weight hop, top to bottom)",
              A("pe[1][0]:b_q"), B("pe[0][0]:b_q"), A("pe[0][0]:b_q"))

    # 5. cswitch vector bit order
    print("[5] i_cswitch_arr bit order  (PE[0][i].cswitch_q  vs  bit i of vector)")
    vec = B("port:i_cswitch_arr")
    for label, f in (("MSB is index 0 (SV [0:X-1] order)", lambda i: (vec >> (X - 1 - i)) & 1),
                     ("LSB is index 0                    ", lambda i: (vec >> i) & 1)):
        rs = [rate(A("pe[0][%d]:cswitch_q" % i), f(i), 0, en)[0] for i in range(X)]
        print("   %s  mean match %6.2f%%" % (label, 100 * np.nanmean(rs)))
    print("   (distinct vector values: %d)\n" % len(np.unique(vec)))

    # 6. cswitch_q == cswitch_q_ext
    eq = [np.mean(A("pe[%d][%d]:cswitch_q" % (j, i)) == A("pe[%d][%d]:cswitch_q_ext" % (j, i)))
          for j in range(Y) for i in range(X)]
    print("[6] cswitch_q == cswitch_q_ext over all PEs: min match %.2f%%\n" % (100 * min(eq)))

    # 7. zero detection and the zero-gated operand register
    za = B("port:i_a_arr[0]")
    zb = B("port:i_b_arr[0]")
    zero_d = ((za == 0) | (zb == 0)).astype(np.int64)
    r, k = rate(A("pe[0][0]:zero_det_q0"), zero_d, 0, en)
    print("[7] PE[0][0].zero_det_q0 == (i_a==0 || i_b==0) sampled before the edge: %.2f%% (%d cycles, %d zero cycles)" %
          (100 * r, k, int(zero_d[en].sum())))
    exp_a = np.where(zero_d == 1, B("pe[0][0]:a_zd_q"), za)
    r, k = rate(A("pe[0][0]:a_zd_q"), exp_a, 0, en)
    print("[8] PE[0][0].a_zd_q == (zero ? hold : i_a):  %.2f%% (%d cycles)\n" % (100 * r, k))

    # 9. hold when pipeline is stalled
    stall = (B("port:i_pipeline_en") == 0) & (B("port:i_rstn") == 1) & (B("port:i_reg_clear") == 0)
    if stall.sum():
        r, k = rate(A("pe[0][0]:a_q"), B("pe[0][0]:a_q"), 0, stall)
        print("[9] a_q holds while i_pipeline_en=0: %.2f%% (%d stall cycles)" % (100 * r, k))
    else:
        print("[9] no stall cycles in this trace (i_pipeline_en never 0) - hold behaviour untested")


if __name__ == "__main__":
    main()
#!/usr/bin/env python3
"""Check the accumulator / scan-chain rules and the fp16 FMA arithmetic of the
SAURIA PE directly against an RTL trace (no C++ needed).

For every PE and every cycle n (see docs/pe_rtl_spec.md, sec. 3-5):

  operands : a_op = a_zd_q after edge n-2,  b_op = b_zd_q after edge n-2
             (they reach the multiplier register at edge n-1, the adder at n)
  cs       = cswitch_q_ext before edge n        zq1 = zero_det_q1 before edge n
  update   = en[n] && en[n-1] && (cs || !zq1)    (acc_read_en)
  addend   = cs ? mac_sc_q : mac_q              (values before edge n)
  product  = (zq1 && cs) ? 0 : a_op * b_op
  expect   mac_q after edge n = RNE_fp16(product + addend)   if update, else hold
  scan     mac_sc_q after edge n = cs ? mac_q : i_c   if (cscan_en|cs)&en, else hold
             i_c = mac_sc_q of the right neighbour (port i_c_arr[j] at the edge)

The reference arithmetic is IEEE binary16 with a single rounding (RNE): the
exact product is formed in float64 (22 bits fit), added to the addend in
float64 and rounded once to fp16. Mismatches are classified so that known
non-IEEE behaviour of the RTL FMA (overflow without saturation, subnormal
inputs, ...) can be told apart from real rule errors.

Usage: python3 scripts/probe_fma.py traces/trace.npz
"""
import re
import sys

import numpy as np

MIN_NORMAL = 2.0 ** -14


def f64(bits):
    return bits.astype(np.uint16).view(np.float16).astype(np.float64)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    z = np.load(sys.argv[1], allow_pickle=False)
    names = [str(n) for n in z["names"]]
    idx = {n: i for i, n in enumerate(names)}
    B, A = z["before"], z["after"]
    N = B.shape[0]
    b = lambda n: B[:, idx[n]].astype(np.int64)
    a = lambda n: A[:, idx[n]].astype(np.int64)

    pes = [tuple(int(x) for x in re.findall(r"\d+", n.split(":")[0]))
           for n in names if n.endswith(":a_q") or n.endswith(":mac_q")]
    Y = max(j for j, _ in pes) + 1
    X = max(i for _, i in pes) + 1

    rstn = b("port:i_rstn") == 1
    clr = b("port:i_reg_clear") == 1
    pen = b("port:i_pipeline_en") == 1
    scan = b("port:i_cscan_en") == 1
    clean = rstn & ~clr
    en = clean & pen
    ok = np.zeros(N, bool)
    ok[2:] = en[2:] & en[1:-1] & clean[:-2]       # product register was refreshed

    tot = dict(upd=0, upd_bad=0, hold=0, hold_bad=0, sc=0, sc_bad=0,
               schold=0, schold_bad=0, prodzero=0)
    cats = {}
    examples = []

    for j in range(Y):
        for i in range(X):
            p = "pe[%d][%d]:" % (j, i)
            cs = b(p + "cswitch_q_ext") == 1
            zq1 = b(p + "zero_det_q1") == 1
            mac_b, mac_a = b(p + "mac_q"), a(p + "mac_q")
            sc_b, sc_a = b(p + "mac_sc_q"), a(p + "mac_sc_q")

            a_op = np.zeros(N, np.int64); a_op[2:] = a(p + "a_zd_q")[:-2]
            b_op = np.zeros(N, np.int64); b_op[2:] = a(p + "b_zd_q")[:-2]
            addend_bits = np.where(cs, sc_b, mac_b)
            prod_zero = zq1 & cs

            fa, fb, fc = f64(a_op), f64(b_op), f64(addend_bits)
            with np.errstate(all="ignore"):
                prod = np.where(prod_zero, 0.0, fa * fb)
                ref = (prod + fc).astype(np.float16)
            ref_bits = ref.view(np.uint16).astype(np.int64)

            # ---- accumulator update --------------------------------------
            upd = ok & (cs | ~zq1)
            bad = upd & (mac_a != ref_bits)
            tot["upd"] += int(upd.sum()); tot["upd_bad"] += int(bad.sum())
            tot["prodzero"] += int((upd & prod_zero).sum())

            # classify mismatches
            fref = ref.astype(np.float64)
            sub = lambda x: (np.abs(x) < MIN_NORMAL) & (x != 0)
            c_ab = ~np.isfinite(fa) | ~np.isfinite(fb) | sub(fa) | sub(fb)
            c_c = ~np.isfinite(fc)
            c_ov = ~np.isfinite(fref)
            c_sub = sub(fref)
            c_zero = fref == 0
            for name, m in (("a/b inf,nan,subnormal", c_ab), ("addend inf/nan", c_c),
                            ("result overflow", c_ov), ("result subnormal", c_sub),
                            ("exact-zero result", c_zero)):
                hit = bad & m
                cats[name] = cats.get(name, 0) + int(hit.sum())
                bad = bad & ~m
            cats["other"] = cats.get("other", 0) + int(bad.sum())
            for n in np.where(bad)[0][:max(0, 8 - len(examples))]:
                examples.append((j, i, int(n), int(a_op[n]), int(b_op[n]), int(addend_bits[n]),
                                 bool(cs[n]), bool(zq1[n]), int(mac_a[n]), int(ref_bits[n])))

            # ---- accumulator hold ----------------------------------------
            # acc_read_en = pipeline_ff_en & (cs | ~zq1): no update when the
            # pipeline is stalled or when a zero product meets no context switch.
            hold = clean & (~pen | (~cs & zq1))
            tot["hold"] += int(hold.sum()); tot["hold_bad"] += int((hold & (mac_a != mac_b)).sum())

            # ---- scan register -------------------------------------------
            ic_b = (b("port:i_c_arr[%d]" % j) if i == X - 1
                    else b("pe[%d][%d]:mac_sc_q" % (j, i + 1)))
            sc_en = en & (scan | cs)
            exp_sc = np.where(cs, mac_b, ic_b)
            tot["sc"] += int(sc_en.sum()); tot["sc_bad"] += int((sc_en & (sc_a != exp_sc)).sum())
            sh = clean & ~sc_en
            tot["schold"] += int(sh.sum()); tot["schold_bad"] += int((sh & (sc_a != sc_b)).sum())

    def line(label, n, bad):
        print("  %-34s %10d checked, %8d mismatches  (%.4f%%)" %
              (label, n, bad, 100.0 * bad / n if n else float("nan")))

    print("trace: %d cycles, array %d x %d\n" % (N, Y, X))
    print("accumulator and scan register rules")
    line("mac_q update (acc_read_en)", tot["upd"], tot["upd_bad"])
    line("mac_q hold", tot["hold"], tot["hold_bad"])
    line("mac_sc_q update (shift / swap)", tot["sc"], tot["sc_bad"])
    line("mac_sc_q hold", tot["schold"], tot["schold_bad"])
    print("  (of the mac_q updates, %d had the product forced to 0 by zq1 && cs)\n" % tot["prodzero"])

    print("mac_q update mismatches by cause (IEEE single-rounding RNE reference):")
    for k, v in cats.items():
        print("  %-28s %d" % (k, v))
    if examples:
        print("\nfirst 'other' mismatches   PE      cycle  a_op   b_op  addend  cs zq1  rtl    ref")
        for e in examples:
            print("                           [%d][%d]  %6d  %04x  %04x  %04x   %d  %d   %04x  %04x" %
                  (e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7], e[8], e[9]))


if __name__ == "__main__":
    main()
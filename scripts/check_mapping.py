#!/usr/bin/env python3
"""Find, for every PE row/column, which VCD port index feeds / reads it.
 a : PE[j][0].a_q          <- i_a_arr[?]
 b : PE[0][i].b_q          <- i_b_arr[?]
 cs: PE[0][i].cswitch_q    <- bit ? of i_cswitch_arr  (also tried both bit orders)
 oc: PE[j][0].mac_sc_q     == o_c_arr[?]  (same cycle, after snapshot)
 ic: PE[j][X-1].mac_sc_q   <- i_c_arr[?]  (scan shift cycles only)
Usage: python3 tools/check_mapping.py trace.npz
"""
import re, sys
import numpy as np

z = np.load(sys.argv[1], allow_pickle=False)
names = [str(n) for n in z["names"]]
idx = {n: i for i, n in enumerate(names)}
B = z["before"].astype(np.int64); A = z["after"].astype(np.int64)
N = B.shape[0]
pes = [tuple(int(x) for x in re.findall(r"\d+", n.split(":")[0])) for n in names if n.endswith(":a_q")]
Y = max(j for j, _ in pes) + 1; X = max(i for _, i in pes) + 1
b = lambda n: B[:, idx[n]]
a = lambda n: A[:, idx[n]]
en = (b("port:i_pipeline_en") == 1) & (b("port:i_rstn") == 1) & (b("port:i_reg_clear") == 0)
print("array %d x %d (Y x X), %d cycles, %d active cycles\n" % (Y, X, N, en.sum()))

def best(target, cands, mask, label):
    sc = []
    for k, c in cands:
        sc.append((float(np.mean((target == c)[mask])) if mask.sum() else float("nan"), k))
    sc.sort(reverse=True)
    top, second = sc[0], sc[1] if len(sc) > 1 else (0, None)
    flag = "" if top[0] > 0.999 else "   <-- NOT EXACT"
    if top[0] - second[0] < 0.05: flag += "   <-- AMBIGUOUS (low discrimination)"
    print("   %-10s -> %-10s %6.2f%%  (runner-up %s %.1f%%)%s" % (label, top[1], 100 * top[0], second[1], 100 * second[0], flag))
    return top[1]

print("[a] PE[j][0].a_q  vs  i_a_arr[k] (before)")
ma = [best(a("pe[%d][0]:a_q" % j), [(k, b("port:i_a_arr[%d]" % k)) for k in range(Y)], en, "row %d" % j) for j in range(Y)]
print("[b] PE[0][i].b_q  vs  i_b_arr[k] (before)")
mb = [best(a("pe[0][%d]:b_q" % i), [(k, b("port:i_b_arr[%d]" % k)) for k in range(X)], en, "col %d" % i) for i in range(X)]
print("[cs] PE[0][i].cswitch_q vs bit k of i_cswitch_arr (before)")
vec = b("port:i_cswitch_arr")
mc = [best(a("pe[0][%d]:cswitch_q" % i), [(k, (vec >> k) & 1) for k in range(X)], en, "col %d" % i) for i in range(X)]
print("[oc] PE[j][0].mac_sc_q  vs  o_c_arr[k] (after, same cycle)")
allm = np.ones(N, bool)
mo = [best(a("pe[%d][0]:mac_sc_q" % j), [(k, a("port:o_c_arr[%d]" % k)) for k in range(Y)], allm, "row %d" % j) for j in range(Y)]
print("[ic] PE[j][X-1].mac_sc_q (after)  vs  i_c_arr[k] (before), scan-shift cycles")
scan = en & (b("port:i_cscan_en") == 1)
mi = []
for j in range(Y):
    m = scan & (b("pe[%d][%d]:cswitch_q_ext" % (j, X - 1)) == 0)
    mi.append(best(a("pe[%d][%d]:mac_sc_q" % (j, X - 1)), [(k, b("port:i_c_arr[%d]" % k)) for k in range(Y)], m, "row %d (%d cyc)" % (j, m.sum())))

def kind(m, n):
    if m == list(range(n)): return "identity"
    if m == list(range(n - 1, -1, -1)): return "reversed (k = N-1-index)"
    return "OTHER: %s" % m
print("\nsummary:  a: %s | b: %s | cswitch bit: %s | o_c: %s | i_c: %s" % (
    kind(ma, Y), kind(mb, X), kind(mc, X), kind(mo, Y), kind(mi, Y)))
#!/usr/bin/env python3
"""Convert a trace .npz (from vcd_to_trace.py) into a flat binary file that the
C++ replay testbench can read with a few fread() calls, plus a names file.

Output files (given -o PREFIX):
  PREFIX.bin    little-endian, no padding
                  char[8]   magic  = "SATRACE1"
                  uint32    ncycles
                  uint32    ncols
                  uint16    before[ncycles][ncols]   (row-major)
                  uint16    after [ncycles][ncols]
  PREFIX.names  one signal name per line; line number == column index

Column names follow vcd_to_trace.py, with ports already in RTL index order:
  port:i_a_arr[j]  port:i_b_arr[i]  port:i_c_arr[j]  port:o_c_arr[j]
  port:i_cswitch_arr (16-bit vector, bit (X-1-i) drives column i)
  port:i_cscan_en  port:i_pipeline_en  port:i_reg_clear  port:i_rstn  port:i_thres
  pe[j][i]:a_q  b_q  cswitch_q  cswitch_q_ext  zero_det_q0  zero_det_q1
                a_zd_q  b_zd_q  mac_q  mac_sc_q

Semantics: before[n] = values held just before rising edge n (what the edge
samples); after[n] = values right after it (registers already updated).

Usage:
  python3 scripts/trace_to_bin.py trace.npz -o build/trace_t4
  python3 scripts/trace_to_bin.py trace.npz -o build/trace_small --max-cycles 3000
"""
import argparse
import struct
import sys

import numpy as np

MAGIC = b"SATRACE1"


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("npz")
    ap.add_argument("-o", "--out", required=True, help="output prefix")
    ap.add_argument("--max-cycles", type=int, default=0,
                    help="keep only the first N cycles (0 = all)")
    args = ap.parse_args()

    z = np.load(args.npz, allow_pickle=False)
    before, after = z["before"], z["after"]
    names = [str(n) for n in z["names"]]
    if before.shape != after.shape or before.shape[1] != len(names):
        sys.exit("error: inconsistent trace shapes")
    if args.max_cycles:
        before, after = before[:args.max_cycles], after[:args.max_cycles]
    if int(max(before.max(), after.max())) > 0xFFFF:
        sys.exit("error: a signal is wider than 16 bits; the format stores uint16")

    n, c = before.shape
    with open(args.out + ".bin", "wb") as f:
        f.write(MAGIC)
        f.write(struct.pack("<II", n, c))
        f.write(np.ascontiguousarray(before, dtype="<u2").tobytes())
        f.write(np.ascontiguousarray(after, dtype="<u2").tobytes())
    with open(args.out + ".names", "w") as f:
        f.write("\n".join(names) + "\n")
    print("wrote %s.bin (%d cycles x %d cols, %.1f MB) and %s.names" %
          (args.out, n, c, (16 + 2 * 2 * n * c) / 1e6, args.out), file=sys.stderr)


if __name__ == "__main__":
    main()
#!/usr/bin/env python3
"""Extract the SAURIA systolic-array boundary and PE-internal signals from a
Verilator VCD into a flat binary trace that the C++ replay testbench reads.

Output files (given -o PREFIX):
  PREFIX.bin    little-endian, no padding
                  char[8]   magic  = "SATRACE1"
                  uint32    ncycles
                  uint32    ncols
                  uint16    before[ncycles][ncols]   (row-major)
                  uint16    after [ncycles][ncols]
  PREFIX.names  one signal name per line; line number == column index

Column names (ports already in RTL index order, see docs/pe_rtl_spec.md 9.1):
  port:i_a_arr[j]  port:i_b_arr[i]  port:i_c_arr[j]  port:o_c_arr[j]
  port:i_cswitch_arr (16-bit vector, bit (X-1-i) drives column i)
  port:i_cscan_en  port:i_pipeline_en  port:i_reg_clear  port:i_rstn  port:i_thres
  pe[j][i]:a_q  b_q  cswitch_q  cswitch_q_ext  zero_det_q0  zero_det_q1
                a_zd_q  b_zd_q  mac_q  mac_sc_q

For every rising edge of sa_array_i.i_clk two snapshots are stored:
  before[n] : signal values held just BEFORE the edge (what the edge samples)
  after[n]  : signal values right AFTER the edge (registers already updated)

The VCD is streamed once and only the signals of interest are tracked, so a
multi-GB file needs only a few hundred MB of RAM.

Usage:
  python3 scripts/vcd_to_trace.py new.vcd -o traces/trace_full
  python3 scripts/vcd_to_trace.py new.vcd -o traces/quick --max-cycles 2000
"""
import argparse
import os
import re
import struct
import sys
import time
from array import array

MAGIC = b"SATRACE1"

# Registers of sa_processing_element that are tracked for every PE.
PE_SIGS = ["a_q", "b_q", "cswitch_q", "cswitch_q_ext", "zero_det_q0",
           "zero_det_q1", "a_zd_q", "b_zd_q", "mac_q", "mac_sc_q"]

RE_Y = re.compile(r"^y_axis\[(\d+)\]$")
RE_X = re.compile(r"^x_axis\[(\d+)\]$")

# First byte of a VCD line, as int.
C_HASH = ord("#")
C_VEC = (ord("b"), ord("B"))
C_SCALAR = frozenset(ord(c) for c in "01xXzZ")


PORT_ARR = re.compile(r"^port:(i_a_arr|i_b_arr|i_c_arr|o_c_arr)\[(\d+)\]$")


def reindex_ports(names):
    """The RTL declares these ports as packed [0:N-1][W-1:0] (element 0 = MSB),
    but Verilator labels the dumped elements from the LSB side, so VCD label k
    is RTL index N-1-k (verified against PE registers, see docs/pe_rtl_spec.md).
    Rename them to RTL indices so every later tool uses RTL numbering."""
    top = {}
    for n in names:
        m = PORT_ARR.match(n)
        if m:
            top[m.group(1)] = max(top.get(m.group(1), 0), int(m.group(2)))
    out = []
    for n in names:
        m = PORT_ARR.match(n)
        if m:
            n = "port:%s[%d]" % (m.group(1), top[m.group(1)] - int(m.group(2)))
        out.append(n)
    return out


def parse_header(f, sa_name, reindex=True):
    """Read the VCD header; return columns and the id -> column map."""
    stack = []
    sa_path = None
    names, widths = [], []
    id_to_cols = {}
    clk_id = None
    timescale = ""
    seen = set()

    for raw in f:
        line = raw.decode("ascii", "replace").strip()
        if line.startswith("$timescale"):
            timescale = line
        elif line.startswith("$scope"):
            tok = line.split()
            stack.append(tok[2])
            if sa_path is None and tok[2] == sa_name:
                sa_path = list(stack)
        elif line.startswith("$upscope"):
            stack.pop()
        elif line.startswith("$var"):
            if sa_path is None or stack[:len(sa_path)] != sa_path:
                continue
            tok = line.split()
            width, vid, name = int(tok[2]), tok[3].encode(), tok[4]
            rel = stack[len(sa_path):]
            key = None
            if not rel:
                if name == "i_clk":
                    clk_id = vid
                elif name.startswith(("i_", "o_")):
                    key = "port:" + name
            elif (len(rel) == 3 and RE_Y.match(rel[0]) and RE_X.match(rel[1])
                  and rel[2] == "sa_processing_element_i" and name in PE_SIGS):
                j = RE_Y.match(rel[0]).group(1)
                i = RE_X.match(rel[1]).group(1)
                key = "pe[%s][%s]:%s" % (j, i, name)
            if key is not None and key not in seen:
                seen.add(key)
                col = len(names)
                names.append(key)
                widths.append(width)
                id_to_cols.setdefault(vid, []).append(col)
        elif line.startswith("$enddefinitions"):
            break

    if sa_path is None:
        sys.exit("error: scope '%s' not found in VCD header" % sa_name)
    if reindex:
        names = reindex_ports(names)
    if clk_id is None:
        sys.exit("error: i_clk not found directly under %s" % ".".join(sa_path))
    return sa_path, names, widths, id_to_cols, clk_id, timescale


def to_int(bits):
    """Binary string (bytes) to int; x/z are treated as 0."""
    try:
        return int(bits, 2)
    except ValueError:
        return int(bits.replace(b"x", b"0").replace(b"X", b"0")
                   .replace(b"z", b"0").replace(b"Z", b"0"), 2)


def read_body(f, id_to_cols, clk_id, ncols, max_cycles, total_size):
    state = [0] * ncols
    clk_state = None
    pend = []
    pend_clk = None
    before_rows, after_rows, times = [], [], []
    cur_t = 0
    get = id_to_cols.get
    n = 0

    def flush(t):
        nonlocal clk_state, pend, pend_clk
        rise = (pend_clk == 1 and clk_state == 0)
        if rise:
            b = array("H", state)
        for cols, v in pend:
            for c in cols:
                state[c] = v
        if rise:
            before_rows.append(b)
            after_rows.append(array("H", state))
            times.append(t)
        if pend_clk is not None:
            clk_state = pend_clk
        pend = []
        pend_clk = None

    t0 = time.time()
    for raw in f:
        c = raw[0]
        if c == C_HASH:
            flush(cur_t)
            cur_t = int(raw[1:])
            if max_cycles and len(times) >= max_cycles:
                break
        elif c in C_VEC:
            sp = raw.find(b" ")
            vid = raw[sp + 1:].strip()
            cols = get(vid)
            if cols is not None:
                pend.append((cols, to_int(raw[1:sp])))
        elif c in C_SCALAR:
            vid = raw[1:].strip()
            v = 1 if c == 49 else 0
            if vid == clk_id:
                pend_clk = v
            else:
                cols = get(vid)
                if cols is not None:
                    pend.append((cols, v))
        n += 1
        if n & 0x3FFFFF == 0:
            pos = f.tell()
            print("  %5.1f%%  cycles=%d  (%.0fs)" %
                  (100.0 * pos / total_size, len(times), time.time() - t0),
                  file=sys.stderr)
    flush(cur_t)
    return before_rows, after_rows, times


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("vcd")
    ap.add_argument("-o", "--out", required=True, help="output prefix (writes PREFIX.bin, PREFIX.names)")
    ap.add_argument("--sa-scope", default="sa_array_i",
                    help="module name of the systolic array scope")
    ap.add_argument("--raw-port-index", action="store_true",
                    help="keep Verilator's VCD port labels (default: re-index to RTL order)")
    ap.add_argument("--max-cycles", type=int, default=0,
                    help="stop after N rising edges (0 = whole file)")
    args = ap.parse_args()

    total = os.path.getsize(args.vcd)
    with open(args.vcd, "rb", buffering=16 * 1024 * 1024) as f:
        sa_path, names, widths, id_to_cols, clk_id, ts = parse_header(
            f, args.sa_scope, not args.raw_port_index)
        if max(widths) > 16:
            sys.exit("error: a signal is wider than 16 bits; the format stores uint16")
        print("scope    : %s" % ".".join(sa_path), file=sys.stderr)
        print("columns  : %d" % len(names), file=sys.stderr)
        print("timescale: %s" % ts, file=sys.stderr)
        before, after, times = read_body(f, id_to_cols, clk_id, len(names),
                                         args.max_cycles, total)

    if not times:
        sys.exit("error: no rising clock edge found")
    if args.max_cycles:
        before, after = before[:args.max_cycles], after[:args.max_cycles]
    n, c = len(before), len(names)
    big = sys.byteorder == "big"
    with open(args.out + ".bin", "wb") as f:
        f.write(MAGIC)
        f.write(struct.pack("<II", n, c))
        for rows in (before, after):
            for row in rows:
                if big:
                    row.byteswap()
                row.tofile(f)
    with open(args.out + ".names", "w") as f:
        f.write("\n".join(names) + "\n")
    print("wrote %s.bin (%d cycles x %d cols, %.1f MB) and %s.names" %
          (args.out, n, c, (16 + 4 * n * c) / 1e6, args.out), file=sys.stderr)


if __name__ == "__main__":
    main()
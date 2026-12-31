// Trace replay testbench (stage 1 + 2: all registers incl. mac_q / mac_sc_q, and o_c_arr).
//
// Reads a trace written by scripts/trace_to_bin.py, drives the SaArray with
// the RTL's own inputs, and after every clock edge compares each PE register
// with what the RTL had at that edge.
//
//   before[n] : inputs sampled by rising edge n  -> driven into the model
//   after[n]  : register values right after edge n -> compared with the model
//
// Timing: clk rises at 5 ns, 15 ns, ... and falls at 10 ns, 20 ns, ...
// Inputs for cycle n+1 are driven and results of cycle n are checked on the
// falling edge, so no delta-cycle ordering tricks are needed.
//
// usage: tb_replay <trace prefix> [--max-cycles N] [--all]
// exit code: 0 pass, 1 mismatch, 2 bad input, 77 trace missing (skipped)
//   --all : report every mismatch (up to 20) instead of stopping at the first

#include <systemc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "sa_array.h"
#include "types.h"

// ---- trace file ------------------------------------------------------------
struct Trace {
    uint32_t n = 0, c = 0;
    std::vector<uint16_t> before, after;
    std::map<std::string, int> col;

    bool load(const std::string& prefix) {
        FILE* f = fopen((prefix + ".bin").c_str(), "rb");
        if (!f) { fprintf(stderr, "cannot open %s.bin\n", prefix.c_str()); return false; }
        char magic[8];
        bool ok = fread(magic, 1, 8, f) == 8 && memcmp(magic, "SATRACE1", 8) == 0 &&
                  fread(&n, 4, 1, f) == 1 && fread(&c, 4, 1, f) == 1;
        if (ok) {
            before.resize((size_t)n * c);
            after.resize((size_t)n * c);
            ok = fread(before.data(), 2, before.size(), f) == before.size() &&
                 fread(after.data(), 2, after.size(), f) == after.size();
        }
        fclose(f);
        if (!ok) { fprintf(stderr, "bad trace file\n"); return false; }
        std::ifstream nf(prefix + ".names");
        std::string s;
        int i = 0;
        while (std::getline(nf, s)) col[s] = i++;
        return (uint32_t)i == c;
    }
    int id(const std::string& name) const {
        auto it = col.find(name);
        if (it == col.end()) { fprintf(stderr, "trace has no column '%s'\n", name.c_str()); exit(2); }
        return it->second;
    }
    uint16_t B(uint32_t cyc, int column) const { return before[(size_t)cyc * c + column]; }
    uint16_t A(uint32_t cyc, int column) const { return after[(size_t)cyc * c + column]; }
};

// ---- registers compared every cycle ----------------------------------------
struct Reg {
    const char* name;
    std::function<uint32_t(const PE&)> get;
};
static const std::vector<Reg>& pe_regs() {
    static const std::vector<Reg> r = {
        {"a_q",           [](const PE& p) { return (uint32_t)p.a_q.read(); }},
        {"b_q",           [](const PE& p) { return (uint32_t)p.b_q.read(); }},
        {"cswitch_q",     [](const PE& p) { return (uint32_t)p.cswitch_q.read(); }},
        {"cswitch_q_ext", [](const PE& p) { return (uint32_t)p.cswitch_q_ext.read(); }},
        {"zero_det_q0",   [](const PE& p) { return (uint32_t)p.zero_det_q0.read(); }},
        {"zero_det_q1",   [](const PE& p) { return (uint32_t)p.zero_det_q1.read(); }},
        {"a_zd_q",        [](const PE& p) { return (uint32_t)p.a_zd_q.read(); }},
        {"b_zd_q",        [](const PE& p) { return (uint32_t)p.b_zd_q.read(); }},
        // stage 2: arithmetic
        {"mac_q",         [](const PE& p) { return (uint32_t)p.mac_q.read(); }},
        {"mac_sc_q",      [](const PE& p) { return (uint32_t)p.mac_sc_q.read(); }},
    };
    return r;
}

// ---- testbench -------------------------------------------------------------
SC_MODULE(Tb) {
    sc_signal<bool> clk, rstn, reg_clear, pipeline_en, cscan_en;
    sc_signal<fp16_t> a[SA_Y], b[SA_X], c[SA_Y];
    sc_signal<bool> cs[SA_X];
    SaArray dut;

    Trace tr;
    uint32_t cycles = 0;
    bool report_all = false;
    int mismatches = 0;

    // column ids resolved once, not per cycle
    int c_rstn, c_clr, c_en, c_scan, c_csw;
    int c_a[SA_Y], c_b[SA_X], c_c[SA_Y], c_oc[SA_Y];
    std::vector<int> c_reg[SA_Y][SA_X];   // [j][i][register index]

    SC_HAS_PROCESS(Tb);
    Tb(sc_module_name name, Trace t, uint32_t max_cycles, bool all)
        : sc_module(name), dut("dut"), tr(std::move(t)), report_all(all) {
        cycles = max_cycles && max_cycles < tr.n ? max_cycles : tr.n;

        dut.clk(clk); dut.rstn(rstn); dut.reg_clear(reg_clear);
        dut.pipeline_en(pipeline_en); dut.cscan_en(cscan_en);
        for (int j = 0; j < SA_Y; ++j) { dut.i_a_arr[j](a[j]); dut.i_c_arr[j](c[j]); }
        for (int i = 0; i < SA_X; ++i) { dut.i_b_arr[i](b[i]); dut.i_cswitch_arr[i](cs[i]); }

        c_rstn = tr.id("port:i_rstn");          c_clr = tr.id("port:i_reg_clear");
        c_en = tr.id("port:i_pipeline_en");     c_scan = tr.id("port:i_cscan_en");
        c_csw = tr.id("port:i_cswitch_arr");
        for (int j = 0; j < SA_Y; ++j) {
            c_a[j] = tr.id("port:i_a_arr[" + std::to_string(j) + "]");
            c_c[j] = tr.id("port:i_c_arr[" + std::to_string(j) + "]");
            c_oc[j] = tr.id("port:o_c_arr[" + std::to_string(j) + "]");
        }
        for (int i = 0; i < SA_X; ++i) c_b[i] = tr.id("port:i_b_arr[" + std::to_string(i) + "]");
        for (int j = 0; j < SA_Y; ++j)
            for (int i = 0; i < SA_X; ++i)
                for (const Reg& r : pe_regs())
                    c_reg[j][i].push_back(tr.id("pe[" + std::to_string(j) + "][" +
                                                std::to_string(i) + "]:" + r.name));

        SC_THREAD(clock_gen);
        SC_THREAD(run);
    }

    void clock_gen() {
        clk = 0;
        for (;;) { wait(5, SC_NS); clk = 1; wait(5, SC_NS); clk = 0; }
    }

    void drive(uint32_t n) {
        rstn = tr.B(n, c_rstn);
        reg_clear = tr.B(n, c_clr);
        pipeline_en = tr.B(n, c_en);
        cscan_en = tr.B(n, c_scan);
        for (int j = 0; j < SA_Y; ++j) { a[j] = tr.B(n, c_a[j]); c[j] = tr.B(n, c_c[j]); }
        for (int i = 0; i < SA_X; ++i) b[i] = tr.B(n, c_b[i]);
        // i_cswitch_arr is one SA_X-bit vector declared [0:X-1]: index 0 is the MSB.
        const uint16_t v = tr.B(n, c_csw);
        for (int i = 0; i < SA_X; ++i) cs[i] = (v >> (SA_X - 1 - i)) & 1;
    }

    // returns true when the cycle is clean
    bool check(uint32_t n) {
        bool clean = true;
        const auto& regs = pe_regs();
        for (int j = 0; j < SA_Y; ++j)
            for (int i = 0; i < SA_X; ++i)
                for (size_t k = 0; k < regs.size(); ++k) {
                    const uint32_t got = regs[k].get(dut.pe(j, i));
                    const uint32_t exp = tr.A(n, c_reg[j][i][k]);
                    if (got == exp) continue;
                    clean = false;
                    if (mismatches++ < 20) {
                        printf("MISMATCH cycle %u  PE[%d][%d].%s  model=0x%04x  rtl=0x%04x\n",
                               n, j, i, regs[k].name, got, exp);
                    }
                    if (!report_all) return false;
                }
        // SA output port o_c_arr[j] = PE[j][0].mac_sc_q
        for (int j = 0; j < SA_Y; ++j) {
            const uint32_t got = dut.o_c(j), exp = tr.A(n, c_oc[j]);
            if (got == exp) continue;
            clean = false;
            if (mismatches++ < 20)
                printf("MISMATCH cycle %u  o_c_arr[%d]  model=0x%04x  rtl=0x%04x\n", n, j, got, exp);
            if (!report_all) return false;
        }
        return clean;
    }

    void run() {
        drive(0);                                  // before the first rising edge
        for (uint32_t n = 0; n < cycles; ++n) {
            wait(clk.negedge_event());             // edge n has happened
            if (!check(n) && !report_all) break;
            if (n + 1 < cycles) drive(n + 1);
        }
        const size_t per_cycle = (size_t)SA_Y * SA_X * pe_regs().size() + SA_Y;
        if (mismatches == 0)
            printf("PASS: %u cycles x %zu register / port values, all bit-exact\n", cycles, per_cycle);
        else
            printf("FAIL: %d mismatch(es)\n", mismatches);
        sc_stop();
    }
};

int sc_main(int argc, char* argv[]) {
    std::string prefix;
    uint32_t max_cycles = 0;
    bool all = false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--max-cycles") && i + 1 < argc) max_cycles = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--all")) all = true;
        else prefix = argv[i];
    }
    if (prefix.empty()) { fprintf(stderr, "usage: %s <trace prefix> [--max-cycles N] [--all]\n", argv[0]); return 2; }

    // A missing trace is not a failure: the traces are generated from the RTL
    // simulation output and are not part of the repository. CTest maps exit
    // code 77 to "skipped" (SKIP_RETURN_CODE).
    if (!std::ifstream(prefix + ".bin")) {
        fprintf(stderr, "SKIP: trace '%s.bin' not found (run 'make trace')\n", prefix.c_str());
        return 77;
    }
    Trace tr;
    if (!tr.load(prefix)) return 2;
    Tb tb("tb", std::move(tr), max_cycles, all);
    sc_start();
    return tb.mismatches ? 1 : 0;
}
#pragma once
// Bit-exact model of the SAURIA fp16 fused multiply-add.
//
// Port of fpnew_fma.sv (PULP FPnew) as configured in SAURIA's fma_wrapper:
//   FpFormat = binary16, FMADD, round-to-nearest-even, MUL_TYPE = 0 (exact
//   multiplier), NumPipeRegs = 0, INTERMEDIATE_PIPELINE_STAGE = 1.
// Inf / NaN handling is NOT modelled (the RTL does not handle them either:
// result_is_special = 0). Overflow is not saturated: the exponent is simply
// truncated to 5 bits, exactly like the RTL.
//
// IMPORTANT, found by comparing with the RTL trace (2,359,552 updates):
// for an effective subtraction without sticky bits the RTL adder adds the
// "carry-in" as -1, not +1 (see ADDER_CARRY_IN below). An IEEE-correct FMA
// differs from the RTL in ~0.05% of the updates by 1 ulp because of this.
//
// The FMA has an intermediate register between multiplier and adder:
//   FmaProd p = fma_mul(a, b);      // evaluated in cycle n-1, registered
//   fp16_t  r = fma_add(p, c, ms);  // evaluated in cycle n with the live addend
// where ms = msel (mul_mux_sel = zero_det_q1 && cswitch_q_ext): the product is
// then forced to 0 and its exponent to 2-BIAS.
//
// Validated bit-exact: scripts/verify_fma_model.py (Python port, full trace)
// and tests/test_fp16_fma (this header vs the Python port).

#include <cstdint>

namespace fma16 {

constexpr int EXP_BITS = 5, MAN_BITS = 10, BIAS = 15;
constexpr int P = MAN_BITS + 1;      // precision bits = 11
constexpr int LOWER = 2 * P + 3;     // width searched by the leading-zero counter = 25
constexpr int W37 = 3 * P + 4;       // sum width without carry = 37
// The value the RTL adds as "carry-in" for an effective subtraction with no
// sticky bits. Standard FPnew would add +1.
constexpr int ADDER_CARRY_IN = -1;

constexpr uint64_t mask(int n) { return (n >= 64) ? ~0ull : ((1ull << n) - 1); }

// Content of the intermediate (product) register.
struct FmaProd {
    uint32_t product = 0;   // 22-bit exact mantissa product
    int exp_prod = 0;       // exponent of the product (biased, can be negative)
    uint8_t sign_a = 0, sign_b = 0;
};

inline bool is_normal(int e) { return e > 0 && e < 31; }

inline FmaProd fma_mul(uint16_t a, uint16_t b) {
    int ea = (a >> 10) & 31, eb = (b >> 10) & 31;
    uint32_t ma = a & 1023, mb = b & 1023;
    uint32_t mant_a = ((is_normal(ea) ? 1u : 0u) << MAN_BITS) | ma;
    uint32_t mant_b = ((is_normal(eb) ? 1u : 0u) << MAN_BITS) | mb;
    bool zero_a = (ea == 0 && ma == 0), zero_b = (eb == 0 && mb == 0);
    FmaProd r;
    r.product = mant_a * mant_b;
    r.exp_prod = (zero_a || zero_b) ? (2 - BIAS) : (ea + eb - BIAS);
    r.sign_a = (a >> 15) & 1;
    r.sign_b = (b >> 15) & 1;
    return r;
}

inline uint16_t fma_add(const FmaProd& ff, uint16_t c, bool msel) {
    const int sc = (c >> 15) & 1, ec = (c >> 10) & 31;
    const uint32_t mc = c & 1023;
    const uint64_t mant_c = ((is_normal(ec) ? 1u : 0u) << MAN_BITS) | mc;

    const int tsign = ff.sign_a ^ ff.sign_b;
    const int eff_sub = tsign ^ sc;
    const int exp_addend = ec + (is_normal(ec) ? 0 : 1);
    const int exp_prod = msel ? (2 - BIAS) : ff.exp_prod;
    const uint64_t product = msel ? 0 : ff.product;
    const int diff = exp_addend - exp_prod;
    const int tent_exp = diff > 0 ? exp_addend : exp_prod;

    int shamt;
    if (diff <= -2 * P - 1)      shamt = 3 * P + 4;
    else if (diff <= P + 2)      shamt = P + 3 - diff;
    else                         shamt = 0;

    // addend alignment: 48-bit {mantissa_c, zeros} shifted right; low P bits are sticky
    uint64_t wide = (mant_c << (3 * P + 4)) & mask(3 * P + 4 + P);
    wide >>= shamt;
    const uint64_t addend_after = wide >> P;
    const int sticky_before = (wide & mask(P)) ? 1 : 0;
    const uint64_t addend_shifted = eff_sub ? (~addend_after & mask(W37)) : addend_after;
    const int64_t carry_in = (eff_sub && !sticky_before) ? ADDER_CARRY_IN : 0;

    const uint64_t prod_shifted = (product << 2) & mask(W37);
    uint64_t sum_raw = (prod_shifted + addend_shifted + (uint64_t)carry_in) & mask(W37 + 1);
    const int sum_carry = (sum_raw >> W37) & 1;
    const uint64_t sum = (eff_sub && !sum_carry) ? ((0 - sum_raw) & mask(W37))
                                                 : (sum_raw & mask(W37));
    int final_sign;
    if (eff_sub && sum_carry == tsign) final_sign = 1;
    else if (eff_sub)                  final_sign = 0;
    else                               final_sign = tsign;

    // normalisation
    const uint64_t lower = sum & mask(LOWER);
    const bool lzc_zero = lower == 0;
    const int lzc = lzc_zero ? LOWER - 1 : __builtin_clzll(lower) - (64 - LOWER);
    int norm_shamt, norm_exp;
    if (diff <= 0 || (eff_sub && diff <= 2)) {
        if (exp_prod - lzc + 1 >= 0 && !lzc_zero) {
            norm_shamt = P + 2 + lzc;
            norm_exp = exp_prod - lzc + 1;
        } else {
            norm_shamt = (P + 2 + exp_prod) & 63;
            norm_exp = 0;
        }
    } else {
        norm_shamt = shamt;
        norm_exp = tent_exp;
    }
    const uint64_t shifted = (sum << norm_shamt) & mask(W37 + 1);
    const uint64_t low37 = shifted & mask(W37);
    uint64_t v;
    int fexp;
    if ((shifted >> W37) & 1)            { v = (shifted >> 1) & mask(W37); fexp = norm_exp + 1; }
    else if ((shifted >> (W37 - 1)) & 1) { v = low37;                       fexp = norm_exp; }
    else if (norm_exp > 1)               { v = (shifted << 1) & mask(W37);  fexp = norm_exp - 1; }
    else                                 { v = low37;                       fexp = 0; }

    const uint64_t final_mant = v >> LOWER;                 // P+1 bits, bit 0 = round bit
    const int sticky = ((v & mask(LOWER)) || sticky_before) ? 1 : 0;
    const uint32_t pre_exp = (uint32_t)fexp & mask(EXP_BITS);
    const uint32_t pre_man = (uint32_t)(final_mant >> 1) & mask(MAN_BITS);
    const int rs = (int)(((final_mant & 1) << 1) | sticky);
    const uint32_t pre_abs = (pre_exp << MAN_BITS) | pre_man;

    // fpnew_rounding, RNE
    const uint32_t round_up = (rs == 3) ? 1 : (rs == 2 ? (pre_abs & 1) : 0);
    const uint32_t rounded = (pre_abs + round_up) & mask(EXP_BITS + MAN_BITS);
    const bool exact_zero = (pre_abs == 0) && rs == 0;
    const int sign = (exact_zero && eff_sub) ? 0 : final_sign;
    return (uint16_t)((sign << 15) | rounded);
}

inline uint16_t fma(uint16_t a, uint16_t b, uint16_t c, bool msel = false) {
    return fma_add(fma_mul(a, b), c, msel);
}

}  // namespace fma16
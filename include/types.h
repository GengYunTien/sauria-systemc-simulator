// include/types.h
#pragma once
// Central parameters and types for the SAURIA systolic-array model.
// Everything here mirrors the RTL configuration FP16_8x16

#include <cstdint>

// Array geometry
constexpr int SA_X = 16;  // columns: weights (b) enter at the top of each column
constexpr int SA_Y = 8;   // rows: activations (a) enter at the left of each row

// Operand widths
constexpr int IA_W = 16;  // activation
constexpr int IB_W = 16;  // weight
constexpr int OC_W = 16;  // accumulator / scan-chain word

// Data type
// fp16 values are carried as raw 16-bit patterns, exactly like the RTL wires.
// Stage 1 (no arithmetic) never interprets them; stage 2 will feed them to a
// bit-exact FMA. Do NOT use float here: validation is a bit-exact comparison
// against an RTL trace, so there is no tolerance (the old CMP_EPS is gone).
using fp16_t = uint16_t;

// The RTL zero detector (zero_det_neg.sv, i_thres = 0) tests the BIT PATTERN:
// only +0 (0x0000) counts as zero. -0 (0x8000) is NOT detected as zero.
inline bool fp16_is_zero(fp16_t v) { return v == 0; }
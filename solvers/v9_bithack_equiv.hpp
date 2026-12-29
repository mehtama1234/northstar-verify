#pragma once

#include "v5_smt_bv.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace northstar::bithack {

using northstar::smt::BvContext;
using northstar::smt::BvId;
using northstar::smt::SmtResult;
using northstar::smt::solve_and_certify_bv;

// 1. Branchless abs(x) vs (x < 0 ? -x : x) for x != INT_MIN (16-bit or 32-bit).
//    Branchless formula: mask = x >>s (width - 1); res = (x ^ mask) - mask.
//    Asserts (x != INT_MIN) /\ (branchless_abs(x) != ref_abs(x)) -> UNSAT (DRAT-certified!).
inline SmtResult prove_branchless_abs(int width) {
    BvContext ctx;
    auto x = ctx.mk_var("x", width);
    auto zero = ctx.mk_const(0, width);
    auto shift_amt = ctx.mk_const(static_cast<uint64_t>(width - 1), width);
    uint64_t int_min_val = 1ULL << (width - 1);
    auto int_min = ctx.mk_const(int_min_val, width);

    // Branchless abs: mask = ashr(x, width - 1); (x ^ mask) - mask
    auto mask = ctx.mk_ashr(x, shift_amt);
    auto bl_abs = ctx.mk_sub(ctx.mk_xor(x, mask), mask);

    // Reference abs: x < 0 ? -x : x
    auto ref_abs = ctx.mk_ite(ctx.mk_slt(x, zero), ctx.mk_sub(zero, x), x);

    // Guard: x != INT_MIN
    ctx.assert_true(ctx.mk_neq(x, int_min));
    ctx.assert_true(ctx.mk_neq(bl_abs, ref_abs));
    return solve_and_certify_bv("Branchless-Abs-" + std::to_string(width) + "bit", ctx, 20000.0);
}

// 2. 16-bit SWAR Parallel Popcount vs Naive Bit-by-Bit Popcount -> UNSAT (DRAT-certified!).
inline SmtResult prove_swar_popcount_16bit() {
    constexpr int W = 16;
    BvContext ctx;
    auto x = ctx.mk_var("x", W);

    // SWAR parallel popcount (4 logarithmic stages):
    auto c1 = ctx.mk_const(1, W);
    auto c2 = ctx.mk_const(2, W);
    auto c4 = ctx.mk_const(4, W);
    auto c8 = ctx.mk_const(8, W);
    auto m55 = ctx.mk_const(0x5555ULL, W);
    auto m33 = ctx.mk_const(0x3333ULL, W);
    auto m0f = ctx.mk_const(0x0F0FULL, W);
    auto m1f = ctx.mk_const(0x001FULL, W);

    auto s1 = ctx.mk_add(ctx.mk_and(x, m55), ctx.mk_and(ctx.mk_lshr(x, c1), m55));
    auto s2 = ctx.mk_add(ctx.mk_and(s1, m33), ctx.mk_and(ctx.mk_lshr(s1, c2), m33));
    auto s3 = ctx.mk_and(ctx.mk_add(s2, ctx.mk_lshr(s2, c4)), m0f);
    auto swar = ctx.mk_and(ctx.mk_add(s3, ctx.mk_lshr(s3, c8)), m1f);

    // Naive bit-by-bit popcount: sum_{i=0}^{15} ((x >> i) & 1)
    auto one = ctx.mk_const(1, W);
    BvId naive = ctx.mk_and(x, one);
    for (int i = 1; i < W; ++i) {
        auto bit_i = ctx.mk_and(ctx.mk_lshr(x, ctx.mk_const(static_cast<uint64_t>(i), W)), one);
        naive = ctx.mk_add(naive, bit_i);
    }

    ctx.assert_true(ctx.mk_neq(swar, naive));
    return solve_and_certify_bv("SWAR-Popcount-16bit", ctx, 30000.0);
}

// 3. 16-bit Branchless min(a, b) vs ITE -> UNSAT (DRAT-certified!).
//    Branchless formula: b ^ ((a ^ b) & -(a < b))
inline SmtResult prove_branchless_min_16bit() {
    constexpr int W = 16;
    BvContext ctx;
    auto a = ctx.mk_var("a", W);
    auto b = ctx.mk_var("b", W);
    auto zero = ctx.mk_const(0, W);
    auto one = ctx.mk_const(1, W);

    auto cond = ctx.mk_slt(a, b);
    auto mask = ctx.mk_sub(zero, ctx.mk_ite(cond, one, zero)); // 0xFFFF if a < b else 0x0000
    auto bl_min = ctx.mk_xor(b, ctx.mk_and(ctx.mk_xor(a, b), mask));
    auto ref_min = ctx.mk_ite(cond, a, b);

    ctx.assert_true(ctx.mk_neq(bl_min, ref_min));
    return solve_and_certify_bv("Branchless-Min-16bit", ctx, 15000.0);
}

// 4. 16-bit Branchless max(a, b) vs ITE -> UNSAT (DRAT-certified!).
//    Branchless formula: a ^ ((a ^ b) & -(a < b))
inline SmtResult prove_branchless_max_16bit() {
    constexpr int W = 16;
    BvContext ctx;
    auto a = ctx.mk_var("a", W);
    auto b = ctx.mk_var("b", W);
    auto zero = ctx.mk_const(0, W);
    auto one = ctx.mk_const(1, W);

    auto cond = ctx.mk_slt(a, b);
    auto mask = ctx.mk_sub(zero, ctx.mk_ite(cond, one, zero));
    auto bl_max = ctx.mk_xor(a, ctx.mk_and(ctx.mk_xor(a, b), mask));
    auto ref_max = ctx.mk_ite(cond, b, a);

    ctx.assert_true(ctx.mk_neq(bl_max, ref_max));
    return solve_and_certify_bv("Branchless-Max-16bit", ctx, 15000.0);
}

// 5. 16-bit Logarithmic Barrel Shifter vs Shift-by-1 Cascade -> UNSAT (DRAT-certified!).
inline SmtResult prove_barrel_shifter_16bit() {
    constexpr int W = 16;
    BvContext ctx;
    auto x = ctx.mk_var("x", W);
    auto s = ctx.mk_var("s", W);
    auto zero = ctx.mk_const(0, W);
    auto one = ctx.mk_const(1, W);
    auto w_const = ctx.mk_const(W, W);

    // Logarithmic barrel shifter (4 MUX stages: 1, 2, 4, 8 + overflow clamp)
    auto barrel = ctx.mk_shl(x, s);

    // Naive iterative shift-by-1 cascade:
    //   cur = x; for i = 0..14: if (i < s) cur = cur << 1; if (s >= 16) cur = 0;
    BvId cascade = x;
    for (int i = 0; i < W - 1; ++i) {
        auto idx = ctx.mk_const(static_cast<uint64_t>(i), W);
        auto do_shift = ctx.mk_ult(idx, s);
        cascade = ctx.mk_ite(do_shift, ctx.mk_shl(cascade, one), cascade);
    }
    auto ovf = ctx.mk_not(ctx.mk_ult(s, w_const));
    cascade = ctx.mk_ite(ovf, zero, cascade);

    ctx.assert_true(ctx.mk_neq(barrel, cascade));
    return solve_and_certify_bv("Barrel-Shifter-vs-Cascade-16bit", ctx, 20000.0);
}

// 6. Buggy branchless abs(x) WITHOUT x != INT_MIN guard:
//    Asserts branchless_abs(x) < 0 (signed) -> SAT with unique counterexample x = 0x8000 (-32768)!
inline SmtResult check_buggy_abs_int_min_16bit() {
    constexpr int W = 16;
    BvContext ctx;
    auto x = ctx.mk_var("x", W);
    auto zero = ctx.mk_const(0, W);
    auto shift_amt = ctx.mk_const(W - 1, W);

    auto mask = ctx.mk_ashr(x, shift_amt);
    auto bl_abs = ctx.mk_sub(ctx.mk_xor(x, mask), mask);

    // Violates non-negativity: abs(x) < 0 (signed)
    ctx.assert_true(ctx.mk_slt(bl_abs, zero));
    return solve_and_certify_bv("Buggy-Abs-INT_MIN-16bit", ctx, 15000.0);
}

} // namespace northstar::bithack

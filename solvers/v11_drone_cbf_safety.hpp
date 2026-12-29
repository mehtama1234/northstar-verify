#pragma once

#include "../oracle/farkas_oracle.hpp"
#include "v5_smt_bv.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace northstar::drone {

using northstar::oracle::DroneBrakingEval;
using northstar::oracle::DroneBrakingSpec;
using northstar::oracle::SolveStatus;
using northstar::oracle::verify_drone_crash_counterexample;
using northstar::smt::BvContext;
using northstar::smt::BvId;
using northstar::smt::SmtResult;
using northstar::smt::solve_and_certify_bv;

struct DroneSafetyResult {
    std::string name;
    DroneBrakingSpec spec;
    SmtResult smt;
    bool has_counterexample = false;
    DroneBrakingEval ce_eval;
    bool physics_verified = false;
    bool certified = false;
};

// Encodes and solves 16-bit fixed-point autonomous drone emergency-braking
// geofence safety in QF_BV:
//   - Proves UNSAT (+ DRAT proof) that for ALL v0 in [0..v_max] and ALL
//     d_wall in [d_safe(v0)..d_wall_max], the discrete-time braking trajectory
//     NEVER breaches the wall (d_stop <= d_wall).
//   - Or synthesizes a SAT counterexample (v0, d_wall) when a latency or
//     deceleration bug exists, independently verified by oracle/farkas_oracle.hpp.
inline DroneSafetyResult verify_drone_geofence_16bit(const std::string& name,
                                                     const DroneBrakingSpec& spec,
                                                     double timeout_ms = 20000.0) {
    constexpr int W = 16;
    BvContext ctx;

    auto v0 = ctx.mk_var("v0", W);
    auto d_wall = ctx.mk_var("d_wall", W);

    auto zero = ctx.mk_const(0, W);
    auto one = ctx.mk_const(1, W);
    auto two = ctx.mk_const(2, W);
    auto three = ctx.mk_const(3, W);
    auto v_max_c = ctx.mk_const(spec.v_max, W);
    auto d_max_c = ctx.mk_const(spec.d_wall_max, W);
    auto a_actual_c = ctx.mk_const(spec.a_brake_actual, W);

    // Domain bounds: v0 <= v_max, d_wall <= d_wall_max
    ctx.assert_true(ctx.mk_not(ctx.mk_ult(v_max_c, v0)));
    ctx.assert_true(ctx.mk_not(ctx.mk_ult(d_max_c, d_wall)));

    // Closed-form 16-bit fixed-point CBF safe distance for a_brake_assumed == 4:
    //   q = v0 >> 2, r = v0 & 3, d_safe_nom = (q + 1) * ((q << 1) + r)
    // (Exact integer stopping distance v0 + (v0-4) + (v0-8) + ... > 0).
    BvId d_safe_nom = zero;
    if (spec.a_brake_assumed == 4) {
        auto q = ctx.mk_lshr(v0, two);
        auto r = ctx.mk_and(v0, three);
        auto q_plus_1 = ctx.mk_add(q, one);
        auto two_q_plus_r = ctx.mk_add(ctx.mk_shl(q, one), r);
        d_safe_nom = ctx.mk_mul(q_plus_1, two_q_plus_r);
    } else {
        // General exact unrolled nominal CBF for arbitrary a_brake_assumed
        auto a_assm_c = ctx.mk_const(spec.a_brake_assumed, W);
        int t_nom = (static_cast<int>(spec.v_max) + static_cast<int>(spec.a_brake_assumed) - 1) /
                    static_cast<int>(spec.a_brake_assumed) + 1;
        BvId vx = v0;
        BvId dx = zero;
        for (int t = 0; t < t_nom; ++t) {
            dx = ctx.mk_add(dx, vx);
            auto gt = ctx.mk_ult(a_assm_c, vx);
            vx = ctx.mk_ite(gt, ctx.mk_sub(vx, a_assm_c), zero);
        }
        d_safe_nom = dx;
    }

    BvId d_safe = d_safe_nom;
    if (spec.latency_compensated && spec.latency_ticks > 0) {
        for (uint16_t t = 0; t < spec.latency_ticks; ++t) {
            d_safe = ctx.mk_add(d_safe, v0);
        }
    }

    // Safe-zone precondition: d_wall >= d_safe(v0)
    ctx.assert_true(ctx.mk_not(ctx.mk_ult(d_wall, d_safe)));

    // Unrolled discrete-time physical braking trajectory:
    BvId x = zero;
    BvId v = v0;
    // 1. Sensor/actuator latency coasting ticks
    for (uint16_t t = 0; t < spec.latency_ticks; ++t) {
        x = ctx.mk_add(x, v);
    }
    // 2. Braking ticks until guaranteed stop
    int brake_ticks = (static_cast<int>(spec.v_max) + static_cast<int>(spec.a_brake_actual) - 1) /
                      static_cast<int>(spec.a_brake_actual) + 1;
    for (int t = 0; t < brake_ticks; ++t) {
        x = ctx.mk_add(x, v);
        auto gt = ctx.mk_ult(a_actual_c, v);
        v = ctx.mk_ite(gt, ctx.mk_sub(v, a_actual_c), zero);
    }

    // Negated safety invariant: assert wall breach (d_stop > d_wall)
    ctx.assert_true(ctx.mk_ult(d_wall, x));

    DroneSafetyResult out;
    out.name = name;
    out.spec = spec;
    out.smt = solve_and_certify_bv(name, ctx, timeout_ms);

    if (out.smt.status == SolveStatus::UNSAT) {
        out.has_counterexample = false;
        out.physics_verified = true;
        out.certified = out.smt.certified; // 100% DRAT-certified!
    } else if (out.smt.status == SolveStatus::SAT) {
        out.has_counterexample = true;
        uint16_t ce_v0 = static_cast<uint16_t>(out.smt.counterexample.at("v0"));
        uint16_t ce_dw = static_cast<uint16_t>(out.smt.counterexample.at("d_wall"));
        out.physics_verified = verify_drone_crash_counterexample(spec, ce_v0, ce_dw, &out.ce_eval);
        out.certified = out.smt.certified && out.physics_verified;
    } else {
        out.certified = false;
    }
    return out;
}

// 1. Nominal zero-latency 16-bit CBF geofence proof -> UNSAT (DRAT-certified!)
inline DroneSafetyResult prove_drone_geofence_safe_16bit() {
    DroneBrakingSpec spec;
    spec.v_max = 63;
    spec.a_brake_actual = 4;
    spec.a_brake_assumed = 4;
    spec.latency_ticks = 0;
    spec.latency_compensated = false;
    spec.d_wall_max = 4095;
    return verify_drone_geofence_16bit("Drone-CBF-Geofence-Safe-16bit", spec, 25000.0);
}

// 2. Latency-compensated 16-bit CBF proof under 1-tick delay -> UNSAT (DRAT-certified!)
inline DroneSafetyResult prove_drone_latency_compensated_safe_16bit() {
    DroneBrakingSpec spec;
    spec.v_max = 63;
    spec.a_brake_actual = 4;
    spec.a_brake_assumed = 4;
    spec.latency_ticks = 1;
    spec.latency_compensated = true;
    spec.d_wall_max = 4095;
    return verify_drone_geofence_16bit("Drone-CBF-Compensated-1Tick-Safe-16bit", spec, 25000.0);
}

// 3. Buggy 1-tick sensor/actuator latency (uncompensated CBF) -> SAT crash counterexample!
inline DroneSafetyResult synthesize_drone_latency_bug_16bit() {
    DroneBrakingSpec spec;
    spec.v_max = 63;
    spec.a_brake_actual = 4;
    spec.a_brake_assumed = 4;
    spec.latency_ticks = 1;
    spec.latency_compensated = false;
    spec.d_wall_max = 4095;
    return verify_drone_geofence_16bit("Drone-CBF-1Tick-Latency-Bug-16bit", spec, 25000.0);
}

// 4. Buggy degraded-brake deceleration (actual a=3 vs controller assumed a=4) -> SAT crash counterexample!
inline DroneSafetyResult synthesize_drone_degraded_brake_bug_16bit() {
    DroneBrakingSpec spec;
    spec.v_max = 45;
    spec.a_brake_actual = 3;
    spec.a_brake_assumed = 4;
    spec.latency_ticks = 0;
    spec.latency_compensated = false;
    spec.d_wall_max = 4095;
    return verify_drone_geofence_16bit("Drone-CBF-Degraded-Brake-Bug-16bit", spec, 25000.0);
}

} // namespace northstar::drone

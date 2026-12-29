#pragma once

#include "../oracle/drat_checker.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "v4_cdcl_inproc.hpp"
#include "v5_smt_bv.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::kinduction {

using oracle::CNF;
using oracle::DratProof;
using oracle::KInductionCertificate;
using oracle::KInductionVerifyResult;
using oracle::SolveStatus;
using oracle::verify_kinduction_proof;
using smt::BvContext;
using smt::BvId;
using smt::detail_bv::BitBlaster;
using solvers::CdclV4InprocSolver;
using solvers::SolveResultV4;
using solvers::SolverV4Config;

struct KInductionResult {
    std::string name;
    std::string system_domain;
    int k = 1;
    bool base_unsat = false;
    bool step_unsat = false;
    bool certified = false; // 100% DRAT-certified Base + Step via frozen v5 oracle
    int base_vars = 0;
    std::size_t base_clauses = 0;
    uint64_t base_drat_steps = 0;
    int step_vars = 0;
    std::size_t step_clauses = 0;
    uint64_t step_drat_steps = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::string reason;
};

namespace detail_kind {

inline KInductionResult solve_and_certify_pair(const std::string& name,
                                               const std::string& domain,
                                               int k,
                                               const CNF& base_cnf,
                                               const CNF& step_cnf,
                                               double timeout_ms = 30000.0) {
    KInductionResult out;
    out.name = name;
    out.system_domain = domain;
    out.k = k;
    out.base_vars = base_cnf.num_vars;
    out.base_clauses = base_cnf.clauses.size();
    out.step_vars = step_cnf.num_vars;
    out.step_clauses = step_cnf.clauses.size();

    auto t0 = std::chrono::steady_clock::now();

    SolverV4Config cfg;
    cfg.emit_drat_proof = true;
    cfg.enable_vivification = true;
    cfg.enable_clause_minimization = true;

    CdclV4InprocSolver base_solver;
    SolveResultV4 base_res = base_solver.solve(base_cnf, cfg, timeout_ms);
    out.base_unsat = (base_res.status == SolveStatus::UNSAT);

    CdclV4InprocSolver step_solver;
    SolveResultV4 step_res = step_solver.solve(step_cnf, cfg, timeout_ms);
    out.step_unsat = (step_res.status == SolveStatus::UNSAT);

    auto t1 = std::chrono::steady_clock::now();
    out.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    if (!out.base_unsat || !out.step_unsat) {
        out.certified = false;
        out.reason = !out.base_unsat ? "Base case was not UNSAT" : "Inductive step was not UNSAT";
        return out;
    }

    KInductionCertificate cert;
    cert.k = k;
    cert.base_cnf = base_cnf;
    cert.base_drat = std::move(base_res.drat_proof);
    cert.step_cnf = step_cnf;
    cert.step_drat = std::move(step_res.drat_proof);

    auto tv0 = std::chrono::steady_clock::now();
    KInductionVerifyResult vr = verify_kinduction_proof(cert);
    auto tv1 = std::chrono::steady_clock::now();
    out.verify_ms = std::chrono::duration<double, std::milli>(tv1 - tv0).count();

    out.certified = vr.ok;
    out.base_drat_steps = vr.base_stats.total_steps;
    out.step_drat_steps = vr.step_stats.total_steps;
    out.reason = vr.reason;
    return out;
}

// ----------------------------------------------------------------------------
// 1. 4-Track Railway Interlocking Safe Controller (k = 2 Inductive Invariant)
// ----------------------------------------------------------------------------
struct RailState {
    std::array<int, 4> green{};
    int sw_moving = 0;
    std::array<int, 3> timer{};
};

inline RailState alloc_rail_state(BitBlaster& bb) {
    RailState s;
    for (int i = 0; i < 4; ++i) s.green[static_cast<std::size_t>(i)] = bb.new_var();
    s.sw_moving = bb.new_var();
    for (int b = 0; b < 3; ++b) s.timer[static_cast<std::size_t>(b)] = bb.new_var();
    return s;
}

inline RailState init_rail_state(BitBlaster& bb) {
    RailState s;
    for (int i = 0; i < 4; ++i) s.green[static_cast<std::size_t>(i)] = bb.const_false();
    s.sw_moving = bb.const_false();
    for (int b = 0; b < 3; ++b) s.timer[static_cast<std::size_t>(b)] = bb.const_false();
    return s;
}

inline RailState step_rail_state(BitBlaster& bb, const RailState& cur) {
    std::array<int, 4> req{};
    for (int i = 0; i < 4; ++i) req[static_cast<std::size_t>(i)] = bb.new_var();
    int sw_cmd = bb.new_var();

    RailState nxt;
    int any_green = bb.mk_or(bb.mk_or(cur.green[0], cur.green[1]),
                             bb.mk_or(cur.green[2], cur.green[3]));
    nxt.sw_moving = bb.mk_and(sw_cmd, bb.mk_and(-any_green, -cur.sw_moving));

    int can_grant = bb.mk_and(-cur.sw_moving, -nxt.sw_moving);
    nxt.green[0] = bb.mk_and(can_grant, req[0]);
    nxt.green[1] = bb.mk_and(bb.mk_and(can_grant, -req[0]), req[1]);
    nxt.green[2] = bb.mk_and(bb.mk_and(bb.mk_and(can_grant, -req[0]), -req[1]), req[2]);
    nxt.green[3] = bb.mk_and(bb.mk_and(bb.mk_and(bb.mk_and(can_grant, -req[0]), -req[1]), -req[2]), req[3]);

    int t0 = -cur.timer[0];
    int c0 = cur.timer[0];
    int t1 = bb.mk_xor(cur.timer[1], c0);
    int c1 = bb.mk_and(cur.timer[1], c0);
    int t2 = bb.mk_xor(cur.timer[2], c1);
    nxt.timer = {t0, t1, t2};
    return nxt;
}

inline int rail_violation_lit(BitBlaster& bb, const RailState& s) {
    int viol = bb.const_false();
    for (int i = 0; i < 4; ++i) {
        int sw_viol = bb.mk_and(s.sw_moving, s.green[static_cast<std::size_t>(i)]);
        viol = bb.mk_or(viol, sw_viol);
        for (int j = i + 1; j < 4; ++j) {
            int mutex_viol = bb.mk_and(s.green[static_cast<std::size_t>(i)],
                                       s.green[static_cast<std::size_t>(j)]);
            viol = bb.mk_or(viol, mutex_viol);
        }
    }
    return viol;
}

// ----------------------------------------------------------------------------
// 2. 2-Phase Traffic / Mutual-Exclusion Arbiter (k = 2 Inductive Invariant)
// ----------------------------------------------------------------------------
struct ArbiterState {
    int ns_green = 0;
    int ew_green = 0;
    int all_red = 0;
    int turn = 0; // 0 = NS priority, 1 = EW priority
};

inline ArbiterState alloc_arbiter_state(BitBlaster& bb) {
    return {bb.new_var(), bb.new_var(), bb.new_var(), bb.new_var()};
}

inline ArbiterState init_arbiter_state(BitBlaster& bb) {
    return {bb.const_false(), bb.const_false(), bb.const_true(), bb.const_false()};
}

inline ArbiterState step_arbiter_state(BitBlaster& bb, const ArbiterState& cur) {
    int req_ns = bb.new_var();
    int req_ew = bb.new_var();
    int clear_cmd = bb.new_var();

    // When cur.all_red == 1: grant at most one direction according to turn priority.
    int grant_ns_t0 = bb.mk_and(-cur.turn, req_ns);
    int grant_ew_t0 = bb.mk_and(-cur.turn, bb.mk_and(-req_ns, req_ew));
    int grant_ew_t1 = bb.mk_and(cur.turn, req_ew);
    int grant_ns_t1 = bb.mk_and(cur.turn, bb.mk_and(-req_ew, req_ns));

    int grant_ns = bb.mk_or(grant_ns_t0, grant_ns_t1);
    int grant_ew = bb.mk_or(grant_ew_t0, grant_ew_t1);
    int stay_red = bb.mk_and(-grant_ns, -grant_ew);

    // When cur.all_red == 0: either clear to all_red or hold current green phase.
    int hold_ns = bb.mk_and(-clear_cmd, cur.ns_green);
    int hold_ew = bb.mk_and(-clear_cmd, cur.ew_green);

    ArbiterState nxt;
    nxt.ns_green = bb.mk_ite(cur.all_red, grant_ns, hold_ns);
    nxt.ew_green = bb.mk_ite(cur.all_red, grant_ew, hold_ew);
    nxt.all_red = bb.mk_ite(cur.all_red, stay_red, clear_cmd);
    int next_turn_from_red = bb.mk_ite(grant_ns, bb.const_true(),
                                       bb.mk_ite(grant_ew, bb.const_false(), cur.turn));
    nxt.turn = bb.mk_ite(cur.all_red, next_turn_from_red, cur.turn);
    return nxt;
}

inline int arbiter_violation_lit(BitBlaster& bb, const ArbiterState& s) {
    int both_green = bb.mk_and(s.ns_green, s.ew_green);
    int red_and_green = bb.mk_and(s.all_red, bb.mk_or(s.ns_green, s.ew_green));
    return bb.mk_or(both_green, red_and_green);
}

// ----------------------------------------------------------------------------
// 3. 16-Bit Autonomous Drone Geofence Controller (k = 1 Inductive Invariant)
// ----------------------------------------------------------------------------
inline BvId mk_drone_d_safe_16bit(BvContext& ctx, BvId v) {
    constexpr int W = 16;
    auto one = ctx.mk_const(1, W);
    auto two = ctx.mk_const(2, W);
    auto three = ctx.mk_const(3, W);
    auto q = ctx.mk_lshr(v, two);
    auto r = ctx.mk_and(v, three);
    auto q_plus_1 = ctx.mk_add(q, one);
    auto two_q_plus_r = ctx.mk_add(ctx.mk_shl(q, one), r);
    return ctx.mk_mul(q_plus_1, two_q_plus_r);
}

inline CNF bv_to_cnf(const BvContext& ctx) {
    BitBlaster bb;
    for (BvId a : ctx.assertions()) {
        auto bits = bb.compile_node(ctx, a);
        bb.add_clause({bits[0]});
    }
    return bb.cnf;
}

inline BvId mk_drone_safe_lit(BvContext& ctx, BvId v, BvId d_wall) {
    constexpr int W = 16;
    auto v_max = ctx.mk_const(63, W);
    auto d_max = ctx.mk_const(4095, W);
    auto d_safe = mk_drone_d_safe_16bit(ctx, v);

    auto v_ok = ctx.mk_not(ctx.mk_ult(v_max, v));       // v <= 63
    auto d_ok = ctx.mk_not(ctx.mk_ult(d_max, d_wall));  // d_wall <= 4095
    auto cbf_ok = ctx.mk_not(ctx.mk_ult(d_wall, d_safe)); // d_wall >= d_safe(v)
    return ctx.mk_and(v_ok, ctx.mk_and(d_ok, cbf_ok));
}

} // namespace detail_kind

// 1. Infinite-horizon k-induction proof (k = 2) for 4-Track Railway Interlocking Safe Controller.
inline KInductionResult prove_railway_kinduction_infinite(int k = 2, double timeout_ms = 15000.0) {
    if (k < 1) k = 1;

    // Base Case: I(s_0) /\ T(0..k-1) /\ Violation(0..k-1)
    BitBlaster bb_base;
    std::vector<detail_kind::RailState> b_states;
    b_states.push_back(detail_kind::init_rail_state(bb_base));
    for (int t = 0; t < k - 1; ++t) {
        b_states.push_back(detail_kind::step_rail_state(bb_base, b_states.back()));
    }
    int base_viol = bb_base.const_false();
    for (int t = 0; t < k; ++t) {
        base_viol = bb_base.mk_or(base_viol,
                                  detail_kind::rail_violation_lit(bb_base, b_states[static_cast<std::size_t>(t)]));
    }
    bb_base.add_clause({base_viol});

    // Inductive Step: Safe(0..k-1) /\ T(0..k) /\ Violation(k)
    BitBlaster bb_step;
    std::vector<detail_kind::RailState> s_states;
    s_states.push_back(detail_kind::alloc_rail_state(bb_step));
    for (int t = 0; t < k; ++t) {
        int viol_t = detail_kind::rail_violation_lit(bb_step, s_states.back());
        bb_step.add_clause({-viol_t}); // Safe(t)
        s_states.push_back(detail_kind::step_rail_state(bb_step, s_states.back()));
    }
    bb_step.add_clause({detail_kind::rail_violation_lit(bb_step, s_states.back())}); // Violation(k)

    return detail_kind::solve_and_certify_pair(
        "KInd-Railway-4Track-Safe-Infinite",
        "Railway-Interlocking",
        k,
        bb_base.cnf,
        bb_step.cnf,
        timeout_ms);
}

// 2. Infinite-horizon k-induction proof (k = 2) for 2-Phase Traffic / Mutual-Exclusion Arbiter.
inline KInductionResult prove_traffic_arbiter_kinduction_infinite(int k = 2, double timeout_ms = 15000.0) {
    if (k < 1) k = 1;

    // Base Case: I(s_0) /\ T(0..k-1) /\ Violation(0..k-1)
    BitBlaster bb_base;
    std::vector<detail_kind::ArbiterState> b_states;
    b_states.push_back(detail_kind::init_arbiter_state(bb_base));
    for (int t = 0; t < k - 1; ++t) {
        b_states.push_back(detail_kind::step_arbiter_state(bb_base, b_states.back()));
    }
    int base_viol = bb_base.const_false();
    for (int t = 0; t < k; ++t) {
        base_viol = bb_base.mk_or(base_viol,
                                  detail_kind::arbiter_violation_lit(bb_base, b_states[static_cast<std::size_t>(t)]));
    }
    bb_base.add_clause({base_viol});

    // Inductive Step: Safe(0..k-1) /\ T(0..k) /\ Violation(k)
    BitBlaster bb_step;
    std::vector<detail_kind::ArbiterState> s_states;
    s_states.push_back(detail_kind::alloc_arbiter_state(bb_step));
    for (int t = 0; t < k; ++t) {
        int viol_t = detail_kind::arbiter_violation_lit(bb_step, s_states.back());
        bb_step.add_clause({-viol_t}); // Safe(t)
        s_states.push_back(detail_kind::step_arbiter_state(bb_step, s_states.back()));
    }
    bb_step.add_clause({detail_kind::arbiter_violation_lit(bb_step, s_states.back())}); // Violation(k)

    return detail_kind::solve_and_certify_pair(
        "KInd-Traffic-Mutex-Arbiter-Infinite",
        "Traffic-Arbiter",
        k,
        bb_base.cnf,
        bb_step.cnf,
        timeout_ms);
}

// 3. Infinite-horizon 1-induction proof (k = 1) for 16-Bit Autonomous Drone Geofence Controller.
inline KInductionResult prove_drone_geofence_kinduction_infinite(double timeout_ms = 30000.0) {
    constexpr int W = 16;
    constexpr int k = 1;

    // Base Case: I(v_0 = 0, d_wall_0 <= 4095) /\ Violation(s_0)
    BvContext ctx_base;
    auto v0 = ctx_base.mk_var("v0", W);
    auto d0 = ctx_base.mk_var("d0", W);
    auto zero_b = ctx_base.mk_const(0, W);
    auto dmax_b = ctx_base.mk_const(4095, W);
    ctx_base.assert_true(ctx_base.mk_eq(v0, zero_b));
    ctx_base.assert_true(ctx_base.mk_not(ctx_base.mk_ult(dmax_b, d0)));
    ctx_base.assert_true(ctx_base.mk_not(detail_kind::mk_drone_safe_lit(ctx_base, v0, d0)));

    // Inductive Step: Safe(s_0) /\ T(s_0, v_cmd, s_1) /\ Violation(s_1)
    BvContext ctx_step;
    auto v = ctx_step.mk_var("v", W);
    auto d_wall = ctx_step.mk_var("d_wall", W);
    auto v_cmd = ctx_step.mk_var("v_cmd", W);

    auto zero = ctx_step.mk_const(0, W);
    auto four = ctx_step.mk_const(4, W);
    auto vmax = ctx_step.mk_const(63, W);

    // Precondition: Safe(v, d_wall) and admissible command domain v_cmd <= 63
    ctx_step.assert_true(detail_kind::mk_drone_safe_lit(ctx_step, v, d_wall));
    ctx_step.assert_true(ctx_step.mk_not(ctx_step.mk_ult(vmax, v_cmd)));

    // Transition: drone advances by v -> d_next = d_wall - v
    auto d_next = ctx_step.mk_sub(d_wall, v);
    auto d_safe_cmd = detail_kind::mk_drone_d_safe_16bit(ctx_step, v_cmd);

    // CBF supervisor guard: allow v_cmd iff d_wall >= v and d_next >= d_safe(v_cmd);
    // otherwise engage emergency braking v_brake = max(v - 4, 0).
    auto no_underflow = ctx_step.mk_not(ctx_step.mk_ult(d_wall, v));
    auto cmd_safe = ctx_step.mk_not(ctx_step.mk_ult(d_next, d_safe_cmd));
    auto allow_cmd = ctx_step.mk_and(no_underflow, cmd_safe);

    auto gt_four = ctx_step.mk_ult(four, v);
    auto v_brake = ctx_step.mk_ite(gt_four, ctx_step.mk_sub(v, four), zero);
    auto v_next = ctx_step.mk_ite(allow_cmd, v_cmd, v_brake);

    // Negated postcondition: Violation(v_next, d_next)
    ctx_step.assert_true(ctx_step.mk_not(detail_kind::mk_drone_safe_lit(ctx_step, v_next, d_next)));

    return detail_kind::solve_and_certify_pair(
        "KInd-Drone-Geofence-16bit-Infinite",
        "Autonomous-Drone-CBF",
        k,
        detail_kind::bv_to_cnf(ctx_base),
        detail_kind::bv_to_cnf(ctx_step),
        timeout_ms);
}

} // namespace northstar::kinduction

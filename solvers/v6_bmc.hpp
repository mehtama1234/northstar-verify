#pragma once

#include "../oracle/drat_checker.hpp"
#include "../oracle/sat_oracle.hpp"
#include "v4_cdcl_inproc.hpp"
#include "v5_smt_bv.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::bmc {

struct RailwayState {
    std::array<bool, 4> green = {false, false, false, false};
    bool sw_moving = false;
    uint8_t timer = 0; // 3-bit watchdog cycle counter (0..7)

    bool operator==(const RailwayState& o) const {
        return green == o.green && sw_moving == o.sw_moving && timer == o.timer;
    }
};

struct RailwayInput {
    std::array<bool, 4> req = {false, false, false, false};
    bool sw_cmd = false;
};

inline RailwayState initial_railway_state() {
    return RailwayState{};
}

// Safety invariant:
//   1. Mutual exclusion: no two conflicting tracks are GREEN simultaneously.
//   2. Switch interlock: no track is GREEN while the junction switch is moving.
inline bool is_railway_safe(const RailwayState& s) {
    int green_count = 0;
    for (int i = 0; i < 4; ++i) {
        if (s.green[static_cast<std::size_t>(i)]) {
            ++green_count;
            if (s.sw_moving) {
                return false;
            }
        }
    }
    return green_count <= 1;
}

// Reference C++ transition function for independent counterexample simulation.
inline RailwayState step_railway_fsm(const RailwayState& cur,
                                     const RailwayInput& inp,
                                     bool inject_race_bug) {
    RailwayState next;
    bool any_green = cur.green[0] || cur.green[1] || cur.green[2] || cur.green[3];
    next.sw_moving = inp.sw_cmd && !any_green && !cur.sw_moving;

    bool can_grant = !cur.sw_moving && !next.sw_moving;
    bool g0 = can_grant && inp.req[0];
    bool g1 = can_grant && !inp.req[0] && inp.req[1];
    bool g2 = can_grant && !inp.req[0] && !inp.req[1] && inp.req[2];
    bool g3 = can_grant && !inp.req[0] && !inp.req[1] && !inp.req[2] && inp.req[3];

    // Subtle race-condition bug: on watchdog wrap-around boundary (timer == 6 -> 7),
    // track 2 bypasses track 0's mutual-exclusion interlock when both request simultaneously.
    bool bug_trigger = inject_race_bug &&
                       (cur.timer == 6) &&
                       !cur.sw_moving &&
                       !next.sw_moving &&
                       inp.req[0] &&
                       inp.req[2];

    next.green[0] = g0;
    next.green[1] = g1;
    next.green[2] = g2 || bug_trigger;
    next.green[3] = g3;
    next.timer = static_cast<uint8_t>((cur.timer + 1u) & 7u);
    return next;
}

// Independently verifies a synthesized counterexample trace via direct state-machine simulation.
inline bool verify_railway_counterexample(const std::vector<RailwayState>& trace,
                                          const std::vector<RailwayInput>& inputs,
                                          bool inject_race_bug) {
    if (trace.empty() || trace.size() != inputs.size() + 1) {
        return false;
    }
    if (!(trace[0] == initial_railway_state())) {
        return false;
    }
    for (std::size_t t = 0; t < inputs.size(); ++t) {
        if (!is_railway_safe(trace[t])) {
            return false; // Should be shortest counterexample (safe prior to final state)
        }
        RailwayState expected = step_railway_fsm(trace[t], inputs[t], inject_race_bug);
        if (!(expected == trace[t + 1])) {
            return false;
        }
    }
    return !is_railway_safe(trace.back());
}

struct BmcBoundResult {
    int bound_k = 0;
    oracle::SolveStatus status = oracle::SolveStatus::UNKNOWN;
    bool certified = false; // DRAT-verified if UNSAT; CNF + FSM-simulation verified if SAT
    int cnf_vars = 0;
    std::size_t cnf_clauses = 0;
    uint64_t conflicts = 0;
    uint64_t drat_steps = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::vector<RailwayState> trace;
    std::vector<RailwayInput> inputs;
};

namespace detail_bmc {

struct StateVars {
    std::array<int, 4> green{};
    int sw_moving = 0;
    std::array<int, 3> timer{}; // 3-bit counter, LSB = timer[0]
};

struct InputVars {
    std::array<int, 4> req{};
    int sw_cmd = 0;
};

inline bool model_bit(const std::vector<int>& model, int lit) {
    int var = std::abs(lit);
    int val = model[static_cast<std::size_t>(var)];
    return (lit > 0) ? (val == 1) : (val == 0);
}

} // namespace detail_bmc

// Unrolls the 4-Track Railway Interlocking FSM to exact bound `k` and checks whether
// any safety violation is reachable within steps 0..k.
inline BmcBoundResult check_railway_bmc_bound(int k,
                                              bool inject_race_bug,
                                              double timeout_ms = 10000.0) {
    BmcBoundResult out;
    out.bound_k = k;

    smt::detail_bv::BitBlaster bb;

    std::vector<detail_bmc::StateVars> states(static_cast<std::size_t>(k + 1));
    std::vector<detail_bmc::InputVars> inputs(static_cast<std::size_t>(k));

    // Allocate initial state s_0 (all false / 0).
    for (int i = 0; i < 4; ++i) {
        states[0].green[static_cast<std::size_t>(i)] = bb.const_false();
    }
    states[0].sw_moving = bb.const_false();
    for (int b = 0; b < 3; ++b) {
        states[0].timer[static_cast<std::size_t>(b)] = bb.const_false();
    }

    // Unroll transition relation for t = 0 .. k-1.
    for (int t = 0; t < k; ++t) {
        auto& cur = states[static_cast<std::size_t>(t)];
        auto& nxt = states[static_cast<std::size_t>(t + 1)];
        auto& inp = inputs[static_cast<std::size_t>(t)];

        for (int i = 0; i < 4; ++i) {
            inp.req[static_cast<std::size_t>(i)] = bb.new_var();
        }
        inp.sw_cmd = bb.new_var();

        int any_green = bb.mk_or(bb.mk_or(cur.green[0], cur.green[1]),
                                 bb.mk_or(cur.green[2], cur.green[3]));
        nxt.sw_moving = bb.mk_and(inp.sw_cmd, bb.mk_and(-any_green, -cur.sw_moving));

        int can_grant = bb.mk_and(-cur.sw_moving, -nxt.sw_moving);
        int g0 = bb.mk_and(can_grant, inp.req[0]);
        int g1 = bb.mk_and(bb.mk_and(can_grant, -inp.req[0]), inp.req[1]);
        int g2 = bb.mk_and(bb.mk_and(bb.mk_and(can_grant, -inp.req[0]), -inp.req[1]), inp.req[2]);
        int g3 = bb.mk_and(bb.mk_and(bb.mk_and(bb.mk_and(can_grant, -inp.req[0]), -inp.req[1]), -inp.req[2]), inp.req[3]);

        nxt.green[0] = g0;
        nxt.green[1] = g1;
        if (inject_race_bug) {
            // cur.timer == 6 (binary 110: timer[2]=1, timer[1]=1, timer[0]=0)
            int is_t6 = bb.mk_and(bb.mk_and(cur.timer[2], cur.timer[1]), -cur.timer[0]);
            int bug_trig = bb.mk_and(bb.mk_and(is_t6, can_grant),
                                     bb.mk_and(inp.req[0], inp.req[2]));
            nxt.green[2] = bb.mk_or(g2, bug_trig);
        } else {
            nxt.green[2] = g2;
        }
        nxt.green[3] = g3;

        // 3-bit timer increment: next.timer = (cur.timer + 1) mod 8
        int t0 = -cur.timer[0];
        int c0 = cur.timer[0];
        int t1 = bb.mk_xor(cur.timer[1], c0);
        int c1 = bb.mk_and(cur.timer[1], c0);
        int t2 = bb.mk_xor(cur.timer[2], c1);
        nxt.timer[0] = t0;
        nxt.timer[1] = t1;
        nxt.timer[2] = t2;
    }

    // Assert safety violation at SOME step t in 0..k:
    //   viol(s) = (OR_{i<j} (green[i] & green[j])) OR (OR_i (green[i] & sw_moving))
    int any_violation = bb.const_false();
    for (int t = 0; t <= k; ++t) {
        const auto& s = states[static_cast<std::size_t>(t)];
        int viol_t = bb.const_false();
        for (int i = 0; i < 4; ++i) {
            viol_t = bb.mk_or(viol_t, bb.mk_and(s.green[static_cast<std::size_t>(i)], s.sw_moving));
            for (int j = i + 1; j < 4; ++j) {
                viol_t = bb.mk_or(viol_t, bb.mk_and(s.green[static_cast<std::size_t>(i)],
                                                    s.green[static_cast<std::size_t>(j)]));
            }
        }
        any_violation = bb.mk_or(any_violation, viol_t);
    }
    bb.add_clause({any_violation});

    out.cnf_vars = bb.cnf.num_vars;
    out.cnf_clauses = bb.cnf.clauses.size();

    solvers::SolverV4Config cfg;
    cfg.emit_drat_proof = true;
    auto res = solvers::solve_v4_cdcl_inproc(bb.cnf, cfg, timeout_ms);
    out.status = res.status;
    out.conflicts = res.conflicts;
    out.solve_ms = res.solve_ms;

    auto vstart = std::chrono::steady_clock::now();
    if (res.status == oracle::SolveStatus::UNSAT) {
        oracle::DratCheckStats stats;
        out.certified = oracle::verify_drat_proof(bb.cnf, res.drat_proof, &stats);
        out.drat_steps = stats.total_steps;
    } else if (res.status == oracle::SolveStatus::SAT) {
        bool cnf_ok = oracle::verify_sat_model(bb.cnf, res.model);
        out.trace.resize(static_cast<std::size_t>(k + 1));
        out.inputs.resize(static_cast<std::size_t>(k));
        for (int t = 0; t <= k; ++t) {
            const auto& sv = states[static_cast<std::size_t>(t)];
            auto& st = out.trace[static_cast<std::size_t>(t)];
            for (int i = 0; i < 4; ++i) {
                st.green[static_cast<std::size_t>(i)] =
                    detail_bmc::model_bit(res.model, sv.green[static_cast<std::size_t>(i)]);
            }
            st.sw_moving = detail_bmc::model_bit(res.model, sv.sw_moving);
            uint8_t tv = 0;
            for (int b = 0; b < 3; ++b) {
                if (detail_bmc::model_bit(res.model, sv.timer[static_cast<std::size_t>(b)])) {
                    tv |= static_cast<uint8_t>(1u << b);
                }
            }
            st.timer = tv;
        }
        for (int t = 0; t < k; ++t) {
            const auto& iv = inputs[static_cast<std::size_t>(t)];
            auto& in = out.inputs[static_cast<std::size_t>(t)];
            for (int i = 0; i < 4; ++i) {
                in.req[static_cast<std::size_t>(i)] =
                    detail_bmc::model_bit(res.model, iv.req[static_cast<std::size_t>(i)]);
            }
            in.sw_cmd = detail_bmc::model_bit(res.model, iv.sw_cmd);
        }
        bool sim_ok = verify_railway_counterexample(out.trace, out.inputs, inject_race_bug);
        out.certified = cnf_ok && sim_ok;
    }
    out.verify_ms = solvers::elapsed_ms(vstart);
    return out;
}

} // namespace northstar::bmc

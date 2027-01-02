#pragma once

#include "../oracle/nn_timed_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace northstar::timed_verify {

using namespace northstar::oracle;

enum class TimedStatus : int {
    SAFE = 0,
    UNSAFE = 1,
    UNKNOWN = -1
};

inline const char* timed_status_str(TimedStatus s) {
    switch (s) {
        case TimedStatus::SAFE: return "SAFE";
        case TimedStatus::UNSAFE: return "UNSAFE";
        default: return "UNKNOWN";
    }
}

struct TimedBenchmark {
    std::string name;
    std::string domain;
    std::string time_unit;
    TimedAutomaton ta;
    TimedStatus expected_status = TimedStatus::SAFE;
};

struct TimedVerifyResult {
    std::string name;
    std::string domain;
    std::string time_unit;
    TimedStatus status = TimedStatus::UNKNOWN;
    bool certified = false;
    double solve_ms = 0.0;
    int num_locations = 0;
    int num_clocks = 0;
    uint64_t zones_explored = 0;
    uint64_t invariant_zones = 0;
    uint64_t transitions_checked = 0;
    uint64_t trace_length = 0;
    double counterexample_time = 0.0;
    TimedSafeCert safe_cert;
    TimedCounterexampleCert counterexample;
    std::string oracle_reason;
};

namespace detail {

struct Rat {
    __int128 num = 0;
    __int128 den = 1;

    static __int128 gcd128(__int128 a, __int128 b) {
        if (a < 0) a = -a;
        if (b < 0) b = -b;
        while (b != 0) {
            __int128 t = a % b;
            a = b;
            b = t;
        }
        return a == 0 ? 1 : a;
    }

    static Rat make(__int128 n, __int128 d) {
        if (d < 0) {
            n = -n;
            d = -d;
        }
        __int128 g = gcd128(n, d);
        return {n / g, d / g};
    }

    bool operator<(const Rat& o) const { return num * o.den < o.num * den; }
    bool operator<=(const Rat& o) const { return num * o.den <= o.num * den; }
    bool operator==(const Rat& o) const { return num * o.den == o.num * den; }
    Rat operator+(const Rat& o) const { return make(num * o.den + o.num * den, den * o.den); }
    Rat operator-(const Rat& o) const { return make(num * o.den - o.num * den, den * o.den); }
};

inline bool dbm_canonicalize(SymbolicZone& z) {
    const int n = z.dim;
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < n; ++i) {
            if (z.at(i, k).is_inf) continue;
            for (int j = 0; j < n; ++j) {
                if (z.at(k, j).is_inf) continue;
                DbmEntry cand = dbm_entry_add(z.at(i, k), z.at(k, j));
                if (dbm_entry_less(cand, z.at(i, j))) {
                    z.at(i, j) = cand;
                }
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (dbm_entry_less(z.at(i, i), DbmEntry::le(0))) return false;
    }
    return true;
}

inline bool dbm_apply_ccs(SymbolicZone& z, const std::vector<ClockConstraint>& ccs) {
    for (const auto& cc : ccs) {
        DbmEntry b = cc.strict ? DbmEntry::lt(cc.bound) : DbmEntry::le(cc.bound);
        if (dbm_entry_less(b, z.at(cc.ci, cc.cj))) {
            z.at(cc.ci, cc.cj) = b;
        }
    }
    return dbm_canonicalize(z);
}

inline SymbolicZone dbm_up(const SymbolicZone& z) {
    SymbolicZone r = z;
    for (int i = 1; i < r.dim; ++i) {
        r.at(i, 0) = DbmEntry::inf();
    }
    return r;
}

inline void dbm_reset(SymbolicZone& z, int clock_idx) {
    z.at(clock_idx, 0) = DbmEntry::le(0);
    z.at(0, clock_idx) = DbmEntry::le(0);
    for (int k = 1; k < z.dim; ++k) {
        if (k == clock_idx) continue;
        z.at(clock_idx, k) = z.at(0, k);
        z.at(k, clock_idx) = z.at(k, 0);
    }
}

inline bool dbm_subset(const SymbolicZone& a, const SymbolicZone& b) {
    if (a.location != b.location || a.dim != b.dim) return false;
    for (std::size_t i = 0; i < a.mat.size(); ++i) {
        if (!dbm_entry_leq(a.mat[i], b.mat[i])) return false;
    }
    return true;
}

// Synthesize exact rational delays (zero clock drift) for a discrete edge sequence
// e_0, e_1, ..., e_{L-1} reaching a BAD location by solving the (L+1)x(L+1) timestamp DBM:
//   T_0 = 0 <= T_1 <= T_2 <= ... <= T_L, with delay_s = T_{s+1} - T_s.
inline bool synthesize_exact_timed_trace(const TimedAutomaton& ta,
                                         const std::vector<int>& edge_seq,
                                         TimedCounterexampleCert& out_ce) {
    const int L = static_cast<int>(edge_seq.size());
    const int N = L + 1; // timestamps T_0 .. T_L
    SymbolicZone T;
    T.dim = N;
    T.mat.assign(static_cast<std::size_t>(N * N), DbmEntry::inf());
    for (int i = 0; i < N; ++i) T.at(i, i) = DbmEntry::le(0);

    auto add_diff = [&](int u, int v, int64_t bound, bool strict) {
        // T_u - T_v <=(or <) bound
        DbmEntry b = strict ? DbmEntry::lt(bound) : DbmEntry::le(bound);
        if (dbm_entry_less(b, T.at(u, v))) {
            T.at(u, v) = b;
        }
    };

    // Monotonicity: T_s <= T_{s+1}  <=>  T_s - T_{s+1} <= 0
    for (int s = 0; s < L; ++s) {
        add_diff(s, s + 1, 0, false);
    }

    // Track for each clock c in 1..num_clocks the timestamp index r[c] of its last reset.
    // Clock 0 (zero clock) is handled specially: val(c_0) = 0, val(c_i) = T_cur - T_{r[i]}.
    std::vector<int> last_reset(static_cast<std::size_t>(ta.num_clocks + 1), 0);

    auto apply_clock_cc = [&](int t_idx, const ClockConstraint& cc) {
        if (cc.ci == 0 && cc.cj == 0) {
            // 0 <= bound (constant constraint)
            add_diff(0, 0, cc.bound, cc.strict);
        } else if (cc.ci > 0 && cc.cj == 0) {
            // c_ci = T_{t_idx} - T_{r[ci]} <= bound
            add_diff(t_idx, last_reset[static_cast<std::size_t>(cc.ci)], cc.bound, cc.strict);
        } else if (cc.ci == 0 && cc.cj > 0) {
            // -c_cj = T_{r[cj]} - T_{t_idx} <= bound
            add_diff(last_reset[static_cast<std::size_t>(cc.cj)], t_idx, cc.bound, cc.strict);
        } else {
            // c_ci - c_cj = T_{r[cj]} - T_{r[ci]} <= bound
            add_diff(last_reset[static_cast<std::size_t>(cc.cj)],
                     last_reset[static_cast<std::size_t>(cc.ci)],
                     cc.bound, cc.strict);
        }
    };

    int loc = ta.initial_location;
    // Initial invariant at T_0
    for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
        apply_clock_cc(0, cc);
    }

    for (int s = 0; s < L; ++s) {
        const auto& e = ta.edges[static_cast<std::size_t>(edge_seq[static_cast<std::size_t>(s)])];
        // Invariant of src location at T_{s+1} (after delay d_s = T_{s+1} - T_s)
        for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
            apply_clock_cc(s + 1, cc);
        }
        // Guards of edge e at T_{s+1}
        for (const auto& g : e.guards) {
            apply_clock_cc(s + 1, g);
        }
        // Resets at T_{s+1}
        for (int r : e.resets) {
            last_reset[static_cast<std::size_t>(r)] = s + 1;
        }
        loc = e.dst;
        // Target invariant immediately after transition at T_{s+1}
        for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
            apply_clock_cc(s + 1, cc);
        }
    }

    if (!dbm_canonicalize(T)) {
        return false;
    }

    // Extract exact rational timestamps T_0 = 0, T_1, ..., T_L sequentially.
    std::vector<Rat> ts(static_cast<std::size_t>(N), Rat::make(0, 1));
    for (int i = 1; i < N; ++i) {
        bool has_lo = false;
        Rat lo = Rat::make(0, 1);
        bool lo_strict = false;

        bool has_hi = false;
        Rat hi = Rat::make(0, 1);
        bool hi_strict = false;

        for (int j = 0; j < i; ++j) {
            // T_i - T_j <= T(i, j)  =>  T_i <= T_j + T(i, j)
            const auto& u = T.at(i, j);
            if (!u.is_inf) {
                Rat cand = ts[static_cast<std::size_t>(j)] + Rat::make(u.val, 1);
                if (!has_hi || cand < hi || (cand == hi && u.strict && !hi_strict)) {
                    has_hi = true;
                    hi = cand;
                    hi_strict = u.strict;
                }
            }
            // T_j - T_i <= T(j, i)  =>  T_i >= T_j - T(j, i)
            const auto& l = T.at(j, i);
            if (!l.is_inf) {
                Rat cand = ts[static_cast<std::size_t>(j)] - Rat::make(l.val, 1);
                if (!has_lo || lo < cand || (cand == lo && l.strict && !lo_strict)) {
                    has_lo = true;
                    lo = cand;
                    lo_strict = l.strict;
                }
            }
        }

        if (has_lo && has_hi) {
            if (!lo_strict) {
                ts[static_cast<std::size_t>(i)] = lo;
            } else if (!hi_strict) {
                ts[static_cast<std::size_t>(i)] = hi;
            } else {
                // Both strict: exact rational midpoint (lo + hi) / 2.
                Rat sum = lo + hi;
                ts[static_cast<std::size_t>(i)] = Rat::make(sum.num, sum.den * 2);
            }
        } else if (has_lo) {
            ts[static_cast<std::size_t>(i)] = lo_strict ? (lo + Rat::make(1, 2)) : lo;
        } else if (has_hi) {
            ts[static_cast<std::size_t>(i)] = hi_strict ? (hi - Rat::make(1, 2)) : hi;
        } else {
            ts[static_cast<std::size_t>(i)] = ts[static_cast<std::size_t>(i - 1)];
        }
    }

    out_ce.steps.clear();
    out_ce.steps.reserve(static_cast<std::size_t>(L));
    for (int s = 0; s < L; ++s) {
        Rat d = ts[static_cast<std::size_t>(s + 1)] - ts[static_cast<std::size_t>(s)];
        TimedTraceStep step;
        step.delay_num = static_cast<int64_t>(d.num);
        step.delay_den = static_cast<int64_t>(d.den);
        step.edge_idx = edge_seq[static_cast<std::size_t>(s)];
        out_ce.steps.push_back(step);
    }
    return true;
}

} // namespace detail

// Main v20 Certified Timed-Automata DBM Verifier.
inline TimedVerifyResult verify_timed_automaton(const std::string& name,
                                                const std::string& domain,
                                                const std::string& time_unit,
                                                const TimedAutomaton& ta,
                                                uint64_t max_zones = 4096) {
    auto t0 = std::chrono::steady_clock::now();
    TimedVerifyResult res;
    res.name = name;
    res.domain = domain;
    res.time_unit = time_unit;
    res.num_locations = ta.num_locations;
    res.num_clocks = ta.num_clocks;

    const int dim = ta.num_clocks + 1;

    // Initial symbolic zone: all clocks = 0, then time elapse (up) + initial invariant.
    SymbolicZone z0;
    z0.location = ta.initial_location;
    z0.dim = dim;
    z0.mat.assign(static_cast<std::size_t>(dim * dim), DbmEntry::le(0));
    if (!detail::dbm_apply_ccs(z0, ta.invariants[static_cast<std::size_t>(ta.initial_location)])) {
        res.status = TimedStatus::UNKNOWN;
        res.oracle_reason = "initial zone is empty";
        return res;
    }
    z0 = detail::dbm_up(z0);
    if (!detail::dbm_apply_ccs(z0, ta.invariants[static_cast<std::size_t>(ta.initial_location)])) {
        res.status = TimedStatus::UNKNOWN;
        res.oracle_reason = "initial time-elapsed zone is empty";
        return res;
    }

    struct BfsNode {
        SymbolicZone zone;
        int parent = -1;
        int edge_idx = -1;
        bool active = true;
    };

    std::vector<BfsNode> nodes;
    std::vector<std::vector<int>> reached_by_loc(static_cast<std::size_t>(ta.num_locations));
    std::queue<int> q;

    nodes.push_back(BfsNode{z0, -1, -1, true});
    reached_by_loc[static_cast<std::size_t>(z0.location)].push_back(0);
    q.push(0);

    // Check if initial location is already BAD.
    if (ta.is_bad_location[static_cast<std::size_t>(z0.location)]) {
        res.status = TimedStatus::UNSAFE;
        res.counterexample.steps.clear();
        TimedOracleStats ostats;
        res.certified = verify_timed_counterexample(ta, res.counterexample, &ostats);
        res.oracle_reason = ostats.reason;
        auto t1 = std::chrono::steady_clock::now();
        res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return res;
    }

    while (!q.empty() && nodes.size() < max_zones) {
        const int cur_idx = q.front();
        q.pop();
        if (!nodes[static_cast<std::size_t>(cur_idx)].active) continue;

        const SymbolicZone cur_z = nodes[static_cast<std::size_t>(cur_idx)].zone;
        res.zones_explored++;

        for (int ei = 0; ei < static_cast<int>(ta.edges.size()); ++ei) {
            const auto& e = ta.edges[static_cast<std::size_t>(ei)];
            if (e.src != cur_z.location) continue;

            SymbolicZone nxt = cur_z;
            if (!detail::dbm_apply_ccs(nxt, e.guards)) continue;
            for (int r : e.resets) detail::dbm_reset(nxt, r);
            nxt.location = e.dst;
            if (!detail::dbm_apply_ccs(nxt, ta.invariants[static_cast<std::size_t>(e.dst)])) continue;
            nxt = detail::dbm_up(nxt);
            if (!detail::dbm_apply_ccs(nxt, ta.invariants[static_cast<std::size_t>(e.dst)])) continue;

            // If target is BAD, reconstruct shortest edge sequence and synthesize exact timed trace!
            if (ta.is_bad_location[static_cast<std::size_t>(e.dst)]) {
                std::vector<int> rev_edges;
                rev_edges.push_back(ei);
                int p = cur_idx;
                while (p >= 0 && nodes[static_cast<std::size_t>(p)].parent >= 0) {
                    rev_edges.push_back(nodes[static_cast<std::size_t>(p)].edge_idx);
                    p = nodes[static_cast<std::size_t>(p)].parent;
                }
                std::reverse(rev_edges.begin(), rev_edges.end());

                if (detail::synthesize_exact_timed_trace(ta, rev_edges, res.counterexample)) {
                    res.status = TimedStatus::UNSAFE;
                    res.trace_length = res.counterexample.steps.size();
                    TimedOracleStats ostats;
                    res.certified = verify_timed_counterexample(ta, res.counterexample, &ostats);
                    res.counterexample_time = ostats.total_time_elapsed;
                    res.oracle_reason = ostats.reason;
                } else {
                    res.status = TimedStatus::UNKNOWN;
                    res.oracle_reason = "failed to synthesize exact timed trace";
                }
                auto t1 = std::chrono::steady_clock::now();
                res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
                return res;
            }

            // Subsumption check against existing active zones at e.dst
            bool subsumed = false;
            for (int exist_idx : reached_by_loc[static_cast<std::size_t>(e.dst)]) {
                if (!nodes[static_cast<std::size_t>(exist_idx)].active) continue;
                if (detail::dbm_subset(nxt, nodes[static_cast<std::size_t>(exist_idx)].zone)) {
                    subsumed = true;
                    break;
                }
            }
            if (subsumed) continue;

            // Deactivate any older zone strictly subsumed by nxt to keep certificate compact
            for (int exist_idx : reached_by_loc[static_cast<std::size_t>(e.dst)]) {
                if (!nodes[static_cast<std::size_t>(exist_idx)].active) continue;
                if (detail::dbm_subset(nodes[static_cast<std::size_t>(exist_idx)].zone, nxt)) {
                    nodes[static_cast<std::size_t>(exist_idx)].active = false;
                }
            }

            const int new_idx = static_cast<int>(nodes.size());
            nodes.push_back(BfsNode{std::move(nxt), cur_idx, ei, true});
            reached_by_loc[static_cast<std::size_t>(e.dst)].push_back(new_idx);
            q.push(new_idx);
        }
    }

    if (!q.empty()) {
        res.status = TimedStatus::UNKNOWN;
        res.oracle_reason = "zone exploration budget exceeded";
        auto t1 = std::chrono::steady_clock::now();
        res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return res;
    }

    // Extract active canonical zones as the inductive invariant SAFE certificate.
    res.safe_cert.zones.clear();
    for (const auto& nd : nodes) {
        if (nd.active) {
            res.safe_cert.zones.push_back(nd.zone);
        }
    }
    res.status = TimedStatus::SAFE;
    res.invariant_zones = res.safe_cert.zones.size();

    TimedOracleStats ostats;
    res.certified = verify_timed_safe_certificate(ta, res.safe_cert, &ostats);
    res.transitions_checked = ostats.transitions_checked;
    res.oracle_reason = ostats.reason;

    auto t1 = std::chrono::steady_clock::now();
    res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

// ============================================================================
// Real-Time Safety Protocol Benchmark Suite (6 Protocols: 4 SAFE + 2 UNSAFE)
// ============================================================================
namespace detail {

// Helper: c_k <= b
inline ClockConstraint cc_le(int k, int64_t b) { return {k, 0, b, false}; }
// Helper: c_k < b
inline ClockConstraint cc_lt(int k, int64_t b) { return {k, 0, b, true}; }
// Helper: c_k >= b  <=>  0 - c_k <= -b
inline ClockConstraint cc_ge(int k, int64_t b) { return {0, k, -b, false}; }
// Helper: c_k > b   <=>  0 - c_k < -b
inline ClockConstraint cc_gt(int k, int64_t b) { return {0, k, -b, true}; }

// Build a 3-stage real-time pipeline with stage clock c1 and end-to-end deadline clock c2.
inline TimedAutomaton make_pipeline_ta(const std::string& s0, int64_t s0_min, int64_t s0_max,
                                       const std::string& s1, int64_t s1_min, int64_t s1_max,
                                       const std::string& s2, int64_t s2_min, int64_t s2_max,
                                       int64_t deadline) {
    TimedAutomaton ta;
    // Locations: 0=IDLE, 1=STAGE0, 2=STAGE1, 3=STAGE2, 4=DONE, 5=BAD_DEADLINE_MISS
    ta.num_locations = 6;
    ta.num_clocks = 2; // c1 = stage timer, c2 = total cycle latency timer
    ta.initial_location = 0;
    ta.location_names = {"IDLE", s0, s1, s2, "DONE", "BAD_DEADLINE_MISS"};
    ta.is_bad_location = {false, false, false, false, false, true};
    ta.invariants.resize(6);
    ta.invariants[1] = {cc_le(1, s0_max)};
    ta.invariants[2] = {cc_le(1, s1_max)};
    ta.invariants[3] = {cc_le(1, s2_max)};
    ta.invariants[4] = {cc_le(1, 1)};

    // IDLE -> STAGE0 (trigger event, reset c1, c2)
    ta.edges.push_back({0, 1, "trigger", {}, {1, 2}});
    // STAGE0 -> STAGE1
    ta.edges.push_back({1, 2, "s0_done", {cc_ge(1, s0_min), cc_le(1, s0_max)}, {1}});
    // STAGE1 -> STAGE2
    ta.edges.push_back({2, 3, "s1_done", {cc_ge(1, s1_min), cc_le(1, s1_max)}, {1}});
    // STAGE2 -> DONE (within deadline: c2 <= deadline)
    ta.edges.push_back({3, 4, "commit_ok", {cc_ge(1, s2_min), cc_le(2, deadline)}, {1}});
    // STAGE2 -> BAD_DEADLINE_MISS (deadline missed: c2 > deadline)
    ta.edges.push_back({3, 5, "deadline_miss", {cc_ge(1, s2_min), cc_gt(2, deadline)}, {}});
    // DONE -> IDLE (cycle reset)
    ta.edges.push_back({4, 0, "next_cycle", {}, {1, 2}});
    return ta;
}

// Classic 2-process Fischer real-time mutual exclusion protocol.
// Process i has states: 0=IDLE, 1=REQ, 2=WAIT, 3=CS.
// Shared variable id in {0, 1, 2}.
// Location encoding: (p1 * 4 + p2) * 3 + id  (total 48 locations).
// Safe iff A < B (wait bound B strictly greater than write bound A).
inline TimedAutomaton make_fischer_ta(int64_t A, int64_t B) {
    TimedAutomaton ta;
    ta.num_locations = 48;
    ta.num_clocks = 2; // c1 = process 1 clock, c2 = process 2 clock
    ta.initial_location = 0; // (IDLE=0, IDLE=0, id=0)
    ta.location_names.resize(48);
    ta.is_bad_location.assign(48, false);
    ta.invariants.resize(48);

    auto loc_id = [](int p1, int p2, int id) { return (p1 * 4 + p2) * 3 + id; };
    static const char* kSt[4] = {"IDLE", "REQ", "WAIT", "CS"};

    for (int p1 = 0; p1 < 4; ++p1) {
        for (int p2 = 0; p2 < 4; ++p2) {
            for (int id = 0; id < 3; ++id) {
                int L = loc_id(p1, p2, id);
                ta.location_names[static_cast<std::size_t>(L)] =
                    std::string(kSt[p1]) + "_" + kSt[p2] + "_id" + std::to_string(id);
                if (p1 == 3 && p2 == 3) {
                    ta.is_bad_location[static_cast<std::size_t>(L)] = true; // Mutual exclusion violated!
                }
                if (p1 == 1) ta.invariants[static_cast<std::size_t>(L)].push_back(cc_le(1, A));
                if (p2 == 1) ta.invariants[static_cast<std::size_t>(L)].push_back(cc_le(2, A));
            }
        }
    }

    for (int p1 = 0; p1 < 4; ++p1) {
        for (int p2 = 0; p2 < 4; ++p2) {
            for (int id = 0; id < 3; ++id) {
                int src = loc_id(p1, p2, id);
                // Process 1 transitions
                if (p1 == 0 && id == 0) {
                    ta.edges.push_back({src, loc_id(1, p2, id), "p1_req", {}, {1}});
                } else if (p1 == 1) {
                    ta.edges.push_back({src, loc_id(2, p2, 1), "p1_set_id1", {cc_le(1, A)}, {1}});
                } else if (p1 == 2) {
                    if (id == 1) {
                        ta.edges.push_back({src, loc_id(3, p2, id), "p1_enter_cs", {cc_ge(1, B)}, {}});
                    } else {
                        ta.edges.push_back({src, loc_id(0, p2, id), "p1_retry", {cc_ge(1, B)}, {}});
                    }
                } else if (p1 == 3) {
                    ta.edges.push_back({src, loc_id(0, p2, 0), "p1_exit_cs", {}, {}});
                }

                // Process 2 transitions
                if (p2 == 0 && id == 0) {
                    ta.edges.push_back({src, loc_id(p1, 1, id), "p2_req", {}, {2}});
                } else if (p2 == 1) {
                    ta.edges.push_back({src, loc_id(p1, 2, 2), "p2_set_id2", {cc_le(2, A)}, {2}});
                } else if (p2 == 2) {
                    if (id == 2) {
                        ta.edges.push_back({src, loc_id(p1, 3, id), "p2_enter_cs", {cc_ge(2, B)}, {}});
                    } else {
                        ta.edges.push_back({src, loc_id(p1, 0, id), "p2_retry", {cc_ge(2, B)}, {}});
                    }
                } else if (p2 == 3) {
                    ta.edges.push_back({src, loc_id(p1, 0, 0), "p2_exit_cs", {}, {}});
                }
            }
        }
    }
    return ta;
}

} // namespace detail

inline std::vector<TimedBenchmark> build_timed_benchmark_suite() {
    std::vector<TimedBenchmark> suite;

    // 1. QEC Microsecond Decoder Deadline (SAFE: max 2 + 5 + 2 = 9 us <= 10 us coherence deadline)
    suite.push_back({
        "TA-QEC-Microsecond-Decoder-SAFE",
        "Quantum/QEC",
        "us",
        detail::make_pipeline_ta("SYNDROME", 1, 2, "MWPM_DECODE", 2, 5, "PAULI_FEEDFWD", 1, 2, 10),
        TimedStatus::SAFE
    });

    // 2. Power-Grid Protection Relay Trip (SAFE: max 3 + 4 + 8 = 15 ms <= 20 ms IEEE C37.112)
    suite.push_back({
        "TA-PowerGrid-Protection-Relay-SAFE",
        "PowerGrid",
        "ms",
        detail::make_pipeline_ta("FAULT_DETECT", 1, 3, "OVERCURRENT_CONF", 2, 4, "BREAKER_TRIP", 4, 8, 20),
        TimedStatus::SAFE
    });

    // 3. Autonomous Emergency Braking Watchdog (SAFE: max 15 + 10 + 25 = 50 ms <= 60 ms)
    suite.push_back({
        "TA-AEB-Emergency-Braking-Watchdog-SAFE",
        "Automotive",
        "ms",
        detail::make_pipeline_ta("LIDAR_FUSION", 5, 15, "TTC_DECISION", 4, 10, "HYDRAULIC_RAMP", 10, 25, 60),
        TimedStatus::SAFE
    });

    // 4. Classic 2-Process Fischer Mutual Exclusion (SAFE: A = 2 < B = 4)
    suite.push_back({
        "TA-Fischer-Mutual-Exclusion-SAFE",
        "RealTime/OS",
        "ms",
        detail::make_fischer_ta(2, 4),
        TimedStatus::SAFE
    });

    // 5. Buggy QEC Slow Decoder (UNSAFE: max 2 + 8 + 2 = 12 us > 10 us coherence deadline)
    suite.push_back({
        "TA-QEC-Slow-Decoder-Bug-UNSAFE",
        "Quantum/Bug",
        "us",
        detail::make_pipeline_ta("SYNDROME", 1, 2, "MWPM_DECODE_SLOW", 2, 8, "PAULI_FEEDFWD", 1, 2, 10),
        TimedStatus::UNSAFE
    });

    // 6. Buggy Fischer Mutual Exclusion Race Condition (UNSAFE: A = 4 > B = 2)
    suite.push_back({
        "TA-Fischer-Race-Condition-Bug-UNSAFE",
        "RealTime/Bug",
        "ms",
        detail::make_fischer_ta(4, 2),
        TimedStatus::UNSAFE
    });

    return suite;
}

} // namespace northstar::timed_verify

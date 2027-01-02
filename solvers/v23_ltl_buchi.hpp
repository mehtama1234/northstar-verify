#pragma once

#include "../oracle/ltl_hybrid_oracle.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace northstar::ltl_verify {

struct LtlBenchmark {
    std::string name;
    std::string domain;
    std::string formula_str;
    northstar::oracle::KripkeModel kripke;
    northstar::oracle::BuchiAutomaton neg_buchi;
    northstar::oracle::LtlVerdict expected_verdict = northstar::oracle::LtlVerdict::SATISFIED;
};

struct LtlVerifyResult {
    std::string name;
    std::string domain;
    std::string formula_str;
    northstar::oracle::LtlVerdict verdict = northstar::oracle::LtlVerdict::SATISFIED;
    bool certified = false;
    std::string oracle_reason;
    double solve_ms = 0.0;
    uint64_t kripke_states = 0;
    uint64_t buchi_states = 0;
    uint64_t product_states_explored = 0;
    uint64_t transitions_checked = 0;
    uint64_t scc_count = 0;
    uint64_t lasso_prefix_len = 0;
    uint64_t lasso_cycle_len = 0;
    northstar::oracle::LtlCertificate certificate;
};

namespace detail {

inline std::vector<northstar::oracle::ProductState> product_successors(
    const northstar::oracle::KripkeModel& kripke,
    const northstar::oracle::BuchiAutomaton& buchi,
    northstar::oracle::ProductState u) {
    std::vector<northstar::oracle::ProductState> succs;
    uint32_t lbl = kripke.labels[static_cast<std::size_t>(u.k_state)];
    const auto& k_next = kripke.transitions[static_cast<std::size_t>(u.k_state)];
    const auto& b_edges = buchi.transitions[static_cast<std::size_t>(u.b_state)];
    for (const auto& be : b_edges) {
        if ((lbl & be.guard_mask) != be.guard_val) continue;
        for (int ks : k_next) {
            succs.push_back({ks, be.to});
        }
    }
    return succs;
}

// Courcoubetis-Vardi-Wolper-Yannakakis Nested-DFS with exact lasso extraction.
inline northstar::oracle::LtlCertificate run_nested_dfs(
    const northstar::oracle::KripkeModel& kripke,
    const northstar::oracle::BuchiAutomaton& buchi) {
    using northstar::oracle::LtlCertificate;
    using northstar::oracle::LtlVerdict;
    using northstar::oracle::ProductState;

    std::set<ProductState> visited1;
    std::set<ProductState> visited2;
    std::vector<ProductState> stack1;
    std::map<ProductState, std::size_t> stack1_pos;
    std::vector<ProductState> stack2;

    bool found_lasso = false;
    LtlCertificate cert;

    auto run_dfs2 = [&](auto& self2, ProductState u) -> void {
        if (found_lasso) return;
        visited2.insert(u);
        stack2.push_back(u);

        auto succs = product_successors(kripke, buchi, u);
        for (const auto& v : succs) {
            if (found_lasso) break;
            auto it = stack1_pos.find(v);
            if (it != stack1_pos.end()) {
                // Accepting cycle found!
                // stack1[0..w_idx-1] is prefix;
                // stack1[w_idx..end] + stack2[1..end] is cycle (since stack2[0] == stack1.back()).
                std::size_t w_idx = it->second;
                cert.verdict = LtlVerdict::VIOLATED;
                cert.prefix.assign(stack1.begin(), stack1.begin() + static_cast<std::ptrdiff_t>(w_idx));
                cert.cycle.assign(stack1.begin() + static_cast<std::ptrdiff_t>(w_idx), stack1.end());
                for (std::size_t i = 1; i < stack2.size(); ++i) {
                    cert.cycle.push_back(stack2[i]);
                }
                found_lasso = true;
                break;
            }
            if (!visited2.count(v)) {
                self2(self2, v);
            }
        }
        stack2.pop_back();
    };

    auto run_dfs1 = [&](auto& self1, ProductState u) -> void {
        if (found_lasso) return;
        visited1.insert(u);
        stack1_pos[u] = stack1.size();
        stack1.push_back(u);

        auto succs = product_successors(kripke, buchi, u);
        for (const auto& v : succs) {
            if (found_lasso) break;
            if (!visited1.count(v)) {
                self1(self1, v);
            }
        }

        if (!found_lasso && buchi.accepting[static_cast<std::size_t>(u.b_state)]) {
            if (!visited2.count(u)) {
                run_dfs2(run_dfs2, u);
            }
        }

        stack1_pos.erase(u);
        stack1.pop_back();
    };

    for (int s0 : kripke.initial_states) {
        for (int q0 : buchi.initial_states) {
            ProductState init_ps{s0, q0};
            if (!visited1.count(init_ps) && !found_lasso) {
                run_dfs1(run_dfs1, init_ps);
            }
        }
    }

    if (!found_lasso) {
        cert.verdict = LtlVerdict::SATISFIED;
        cert.reachable_states.assign(visited1.begin(), visited1.end());
    }
    return cert;
}

// Helper: Buchi automaton for negated response formula !(G(p -> F q)) == F(p & G !q)
// AP bits: p_bit, q_bit
inline northstar::oracle::BuchiAutomaton make_neg_response_buchi(uint32_t p_bit, uint32_t q_bit) {
    northstar::oracle::BuchiAutomaton b;
    b.num_states = 2;
    b.initial_states = {0};
    b.accepting = {false, true};
    b.transitions.resize(2);
    // q0 --(true)--> q0
    b.transitions[0].push_back({0, 0u, 0u});
    // q0 --(p & !q)--> q1
    b.transitions[0].push_back({1, p_bit | q_bit, p_bit});
    // q1 --(!q)--> q1
    b.transitions[1].push_back({1, q_bit, 0u});
    return b;
}

// Helper: Buchi automaton for negated safety !(G !(a & b)) == F(a & b)
inline northstar::oracle::BuchiAutomaton make_neg_mutex_safety_buchi(uint32_t a_bit, uint32_t b_bit) {
    northstar::oracle::BuchiAutomaton b;
    b.num_states = 2;
    b.initial_states = {0};
    b.accepting = {false, true};
    b.transitions.resize(2);
    // q0 --(true)--> q0
    b.transitions[0].push_back({0, 0u, 0u});
    // q0 --(a & b)--> q1
    b.transitions[0].push_back({1, a_bit | b_bit, a_bit | b_bit});
    // q1 --(true)--> q1
    b.transitions[1].push_back({1, 0u, 0u});
    return b;
}

// Helper: Buchi automaton for negated strong fairness !(GF try -> GF crit) == GF try & FG !crit
inline northstar::oracle::BuchiAutomaton make_neg_fairness_buchi(uint32_t try_bit, uint32_t crit_bit) {
    northstar::oracle::BuchiAutomaton b;
    b.num_states = 3;
    b.initial_states = {0};
    b.accepting = {false, false, true};
    b.transitions.resize(3);
    // q0 --(true)--> q0
    b.transitions[0].push_back({0, 0u, 0u});
    // q0 --(!crit)--> q1
    b.transitions[0].push_back({1, crit_bit, 0u});
    // q1 --(!crit & !try)--> q1,  q1 --(!crit & try)--> q2
    b.transitions[1].push_back({1, crit_bit | try_bit, 0u});
    b.transitions[1].push_back({2, crit_bit | try_bit, try_bit});
    // q2 (accepting) --(!crit & !try)--> q1, q2 --(!crit & try)--> q2
    b.transitions[2].push_back({1, crit_bit | try_bit, 0u});
    b.transitions[2].push_back({2, crit_bit | try_bit, try_bit});
    return b;
}

// 1. Round-Robin 2-Client Arbiter (SATISFIED: G(req0 -> F grant0))
inline LtlBenchmark make_round_robin_arbiter_bench() {
    using northstar::oracle::KripkeModel;
    // State encoding: turn in {0,1}, req0 in {0,1}, req1 in {0,1}, grant in {0=none, 1=g0, 2=g1}
    // 2 * 2 * 2 * 3 = 24 states
    auto id_of = [](int turn, int r0, int r1, int g) {
        return (((turn * 2 + r0) * 2 + r1) * 3 + g);
    };
    KripkeModel k;
    k.num_states = 24;
    k.num_aps = 4;
    k.ap_names = {"req0", "req1", "grant0", "grant1"};
    k.labels.resize(24, 0u);
    k.transitions.resize(24);
    k.state_names.resize(24);

    constexpr uint32_t REQ0 = 1u << 0;
    constexpr uint32_t REQ1 = 1u << 1;
    constexpr uint32_t G0   = 1u << 2;
    constexpr uint32_t G1   = 1u << 3;

    for (int turn = 0; turn < 2; ++turn) {
        for (int r0 = 0; r0 < 2; ++r0) {
            for (int r1 = 0; r1 < 2; ++r1) {
                for (int g = 0; g < 3; ++g) {
                    int s = id_of(turn, r0, r1, g);
                    uint32_t lbl = 0u;
                    if (r0) lbl |= REQ0;
                    if (r1) lbl |= REQ1;
                    if (g == 1) lbl |= G0;
                    if (g == 2) lbl |= G1;
                    k.labels[static_cast<std::size_t>(s)] = lbl;
                    k.state_names[static_cast<std::size_t>(s)] =
                        "T" + std::to_string(turn) + "_R" + std::to_string(r0) + std::to_string(r1) + "_G" + std::to_string(g);

                    // Compute next grant and next turn from (turn, r0, r1):
                    int ng = 0;
                    int nturn = turn;
                    if (r0 && r1) {
                        ng = (turn == 0) ? 1 : 2;
                        nturn = 1 - turn;
                    } else if (r0) {
                        ng = 1;
                        nturn = 1;
                    } else if (r1) {
                        ng = 2;
                        nturn = 0;
                    } else {
                        ng = 0;
                    }
                    // Pending ungranted request persists; granted/idle client may nondeterministically request again.
                    for (int nr0 = 0; nr0 < 2; ++nr0) {
                        if (r0 && ng != 1 && nr0 == 0) continue; // ungranted req0 stays asserted
                        for (int nr1 = 0; nr1 < 2; ++nr1) {
                            if (r1 && ng != 2 && nr1 == 0) continue; // ungranted req1 stays asserted
                            k.transitions[static_cast<std::size_t>(s)].push_back(id_of(nturn, nr0, nr1, ng));
                        }
                    }
                }
            }
        }
    }
    k.initial_states = {id_of(0, 0, 0, 0), id_of(0, 1, 0, 0), id_of(0, 1, 1, 0), id_of(1, 1, 1, 0)};

    LtlBenchmark b;
    b.name = "LTL-RoundRobin-Arbiter-NoStarvation";
    b.domain = "Hardware/SoC-Arbiter";
    b.formula_str = "G(req0 -> F grant0)";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_response_buchi(REQ0, G0);
    b.expected_verdict = northstar::oracle::LtlVerdict::SATISFIED;
    return b;
}

// 2. AI Campus 100MW Power Failover Liveness (SATISFIED: G(grid_loss -> F backup_online))
inline LtlBenchmark make_ai_campus_failover_bench() {
    using northstar::oracle::KripkeModel;
    // States:
    // 0: NORMAL
    // 1: GRID_LOSS (ap: grid_loss)
    // 2: ATS_DETECT
    // 3: UPS_BRIDGE
    // 4: GEN_START_A
    // 5: GEN_START_B (redundant path)
    // 6: SYNC_BUS
    // 7: BACKUP_ONLINE (ap: backup_online)
    // 8: UTILITY_RESTORE
    constexpr uint32_t GRID_LOSS     = 1u << 0;
    constexpr uint32_t BACKUP_ONLINE = 1u << 1;

    KripkeModel k;
    k.num_states = 9;
    k.num_aps = 2;
    k.ap_names = {"grid_loss", "backup_online"};
    k.state_names = {"NORMAL", "GRID_LOSS", "ATS_DETECT", "UPS_BRIDGE",
                     "GEN_START_A", "GEN_START_B", "SYNC_BUS", "BACKUP_ONLINE", "UTILITY_RESTORE"};
    k.initial_states = {0};
    k.labels = {0u, GRID_LOSS, 0u, 0u, 0u, 0u, 0u, BACKUP_ONLINE, 0u};
    k.transitions = {
        {0, 1},    // NORMAL -> NORMAL or GRID_LOSS
        {2},       // GRID_LOSS -> ATS_DETECT
        {3},       // ATS_DETECT -> UPS_BRIDGE
        {4, 5},    // UPS_BRIDGE -> GEN_START_A or GEN_START_B
        {6},       // GEN_START_A -> SYNC_BUS
        {6},       // GEN_START_B -> SYNC_BUS
        {7},       // SYNC_BUS -> BACKUP_ONLINE
        {7, 8},    // BACKUP_ONLINE -> stay or UTILITY_RESTORE
        {0}        // UTILITY_RESTORE -> NORMAL
    };

    LtlBenchmark b;
    b.name = "LTL-AI-Campus-PowerFailover-Liveness";
    b.domain = "AI-Infrastructure/Power";
    b.formula_str = "G(grid_loss -> F backup_online)";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_response_buchi(GRID_LOSS, BACKUP_ONLINE);
    b.expected_verdict = northstar::oracle::LtlVerdict::SATISFIED;
    return b;
}

// 3. 2-Core MSI Snooping Cache Coherence Safety (SATISFIED: G !(mod0 && mod1))
inline LtlBenchmark make_cache_msi_bench() {
    using northstar::oracle::KripkeModel;
    // States: (c0, c1) in {I=0, S=1, M=2}^2 => 9 states
    // Valid reachable subset: (I,I), (I,S), (S,I), (S,S), (M,I), (I,M). (M,M) is unreachable!
    auto id_of = [](int c0, int c1) { return c0 * 3 + c1; };
    constexpr uint32_t MOD0 = 1u << 0;
    constexpr uint32_t MOD1 = 1u << 1;

    KripkeModel k;
    k.num_states = 9;
    k.num_aps = 2;
    k.ap_names = {"mod0", "mod1"};
    k.labels.resize(9, 0u);
    k.transitions.resize(9);
    const char* sn[3] = {"I", "S", "M"};
    k.state_names.resize(9);

    for (int c0 = 0; c0 < 3; ++c0) {
        for (int c1 = 0; c1 < 3; ++c1) {
            int s = id_of(c0, c1);
            k.state_names[static_cast<std::size_t>(s)] = std::string(sn[c0]) + "_" + sn[c1];
            uint32_t lbl = 0u;
            if (c0 == 2) lbl |= MOD0;
            if (c1 == 2) lbl |= MOD1;
            k.labels[static_cast<std::size_t>(s)] = lbl;

            auto& tr = k.transitions[static_cast<std::size_t>(s)];
            tr.push_back(s); // idle stutter
            // Core 0 BusRd: c0 becomes S; if c1 was M it downgrades to S
            tr.push_back(id_of(1, (c1 == 2) ? 1 : c1));
            // Core 0 BusRdX: c0 becomes M; c1 invalidated to I
            tr.push_back(id_of(2, 0));
            // Core 0 Evict: c0 becomes I
            tr.push_back(id_of(0, c1));
            // Core 1 BusRd: c1 becomes S; if c0 was M it downgrades to S
            tr.push_back(id_of((c0 == 2) ? 1 : c0, 1));
            // Core 1 BusRdX: c1 becomes M; c0 invalidated to I
            tr.push_back(id_of(0, 2));
            // Core 1 Evict: c1 becomes I
            tr.push_back(id_of(c0, 0));
        }
    }
    k.initial_states = {id_of(0, 0)};

    LtlBenchmark b;
    b.name = "LTL-Cache-MSI-Coherence-Safety";
    b.domain = "Hardware/Memory-Coherence";
    b.formula_str = "G !(mod0 && mod1)";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_mutex_safety_buchi(MOD0, MOD1);
    b.expected_verdict = northstar::oracle::LtlVerdict::SATISFIED;
    return b;
}

// 4. Fair Mutex Progress (SATISFIED: GF try -> GF crit)
inline LtlBenchmark make_mutex_fairness_bench() {
    using northstar::oracle::KripkeModel;
    // States:
    // 0: IDLE_T0 (no try, no crit)
    // 1: TRY_P0_WAIT (ap: try; P1 holds lock, P0 next)
    // 2: P1_EXIT_HANDOFF (ap: try; P1 releases lock to P0)
    // 3: P0_CRIT (ap: crit)
    // 4: P0_EXIT (no try, no crit)
    // 5: P1_CRIT_IDLE (P0 not trying)
    constexpr uint32_t TRY  = 1u << 0;
    constexpr uint32_t CRIT = 1u << 1;

    KripkeModel k;
    k.num_states = 6;
    k.num_aps = 2;
    k.ap_names = {"try", "crit"};
    k.state_names = {"IDLE", "TRY_WAIT", "HANDOFF", "P0_CRIT", "P0_EXIT", "P1_CRIT_IDLE"};
    k.initial_states = {0};
    k.labels = {0u, TRY, TRY, CRIT, 0u, 0u};
    k.transitions = {
        {0, 1, 3, 5}, // IDLE -> stay, TRY_WAIT, direct P0_CRIT, or P1_CRIT_IDLE
        {2},          // TRY_WAIT -> HANDOFF (bounded wait!)
        {3},          // HANDOFF -> P0_CRIT
        {4},          // P0_CRIT -> P0_EXIT
        {0, 5},       // P0_EXIT -> IDLE or P1_CRIT_IDLE
        {0, 1}        // P1_CRIT_IDLE -> IDLE or TRY_WAIT
    };

    LtlBenchmark b;
    b.name = "LTL-Mutex-Fairness-Progress";
    b.domain = "OS/Concurrency";
    b.formula_str = "GF try -> GF crit";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_fairness_buchi(TRY, CRIT);
    b.expected_verdict = northstar::oracle::LtlVerdict::SATISFIED;
    return b;
}

// 5. Fixed-Priority Arbiter Starvation Bug (VIOLATED: G(req0 -> F grant0))
inline LtlBenchmark make_priority_arbiter_bug_bench() {
    using northstar::oracle::KripkeModel;
    // States: (r0, r1, g) in {0,1}x{0,1}x{0=none,1=g0,2=g1} = 12 states
    // Client 1 ALWAYS beats Client 0 whenever r1 == 1!
    auto id_of = [](int r0, int r1, int g) { return ((r0 * 2 + r1) * 3 + g); };
    constexpr uint32_t REQ0 = 1u << 0;
    constexpr uint32_t REQ1 = 1u << 1;
    constexpr uint32_t G0   = 1u << 2;
    constexpr uint32_t G1   = 1u << 3;

    KripkeModel k;
    k.num_states = 12;
    k.num_aps = 4;
    k.ap_names = {"req0", "req1", "grant0", "grant1"};
    k.labels.resize(12, 0u);
    k.transitions.resize(12);
    k.state_names.resize(12);

    for (int r0 = 0; r0 < 2; ++r0) {
        for (int r1 = 0; r1 < 2; ++r1) {
            for (int g = 0; g < 3; ++g) {
                int s = id_of(r0, r1, g);
                uint32_t lbl = 0u;
                if (r0) lbl |= REQ0;
                if (r1) lbl |= REQ1;
                if (g == 1) lbl |= G0;
                if (g == 2) lbl |= G1;
                k.labels[static_cast<std::size_t>(s)] = lbl;
                k.state_names[static_cast<std::size_t>(s)] =
                    "R" + std::to_string(r0) + std::to_string(r1) + "_G" + std::to_string(g);

                int ng = 0;
                if (r1) ng = 2;      // BUG: strict priority starves client 0!
                else if (r0) ng = 1;

                for (int nr0 = 0; nr0 < 2; ++nr0) {
                    if (r0 && ng != 1 && nr0 == 0) continue;
                    for (int nr1 = 0; nr1 < 2; ++nr1) {
                        if (r1 && ng != 2 && nr1 == 0) continue;
                        k.transitions[static_cast<std::size_t>(s)].push_back(id_of(nr0, nr1, ng));
                    }
                }
            }
        }
    }
    k.initial_states = {id_of(0, 0, 0)};

    LtlBenchmark b;
    b.name = "LTL-Priority-Arbiter-Starvation-Bug";
    b.domain = "Hardware/SoC-Arbiter";
    b.formula_str = "G(req0 -> F grant0)";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_response_buchi(REQ0, G0);
    b.expected_verdict = northstar::oracle::LtlVerdict::VIOLATED;
    return b;
}

// 6. AI Campus Failover Livelock Bug (VIOLATED: G(grid_loss -> F backup_online))
inline LtlBenchmark make_failover_livelock_bug_bench() {
    using northstar::oracle::KripkeModel;
    // Bug: ATS transfer switch flaps into BREAKER_TRIP and loops back to GRID_LOSS!
    constexpr uint32_t GRID_LOSS     = 1u << 0;
    constexpr uint32_t BACKUP_ONLINE = 1u << 1;

    KripkeModel k;
    k.num_states = 6;
    k.num_aps = 2;
    k.ap_names = {"grid_loss", "backup_online"};
    k.state_names = {"NORMAL", "GRID_LOSS", "ATS_TRY", "BREAKER_TRIP", "GEN_ONLINE", "BACKUP_ONLINE"};
    k.initial_states = {0};
    k.labels = {0u, GRID_LOSS, 0u, 0u, 0u, BACKUP_ONLINE};
    k.transitions = {
        {0, 1},    // NORMAL -> NORMAL or GRID_LOSS
        {2},       // GRID_LOSS -> ATS_TRY
        {3, 4},    // ATS_TRY -> BREAKER_TRIP (bug!) or GEN_ONLINE
        {1},       // BREAKER_TRIP -> GRID_LOSS (livelock!)
        {5},       // GEN_ONLINE -> BACKUP_ONLINE
        {5, 0}     // BACKUP_ONLINE -> stay or NORMAL
    };

    LtlBenchmark b;
    b.name = "LTL-Failover-Livelock-Bug";
    b.domain = "AI-Infrastructure/Power";
    b.formula_str = "G(grid_loss -> F backup_online)";
    b.kripke = std::move(k);
    b.neg_buchi = make_neg_response_buchi(GRID_LOSS, BACKUP_ONLINE);
    b.expected_verdict = northstar::oracle::LtlVerdict::VIOLATED;
    return b;
}

} // namespace detail

inline std::vector<LtlBenchmark> build_ltl_benchmark_suite() {
    return {
        detail::make_round_robin_arbiter_bench(),
        detail::make_ai_campus_failover_bench(),
        detail::make_cache_msi_bench(),
        detail::make_mutex_fairness_bench(),
        detail::make_priority_arbiter_bug_bench(),
        detail::make_failover_livelock_bug_bench(),
    };
}

inline LtlVerifyResult verify_ltl_benchmark(const LtlBenchmark& bench) {
    auto t0 = std::chrono::steady_clock::now();
    auto cert = detail::run_nested_dfs(bench.kripke, bench.neg_buchi);
    auto t1 = std::chrono::steady_clock::now();

    auto rep = northstar::oracle::verify_ltl_certificate(bench.kripke, bench.neg_buchi, cert);

    LtlVerifyResult r;
    r.name = bench.name;
    r.domain = bench.domain;
    r.formula_str = bench.formula_str;
    r.verdict = cert.verdict;
    r.certified = rep.ok;
    r.oracle_reason = rep.reason;
    r.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    r.kripke_states = static_cast<uint64_t>(bench.kripke.num_states);
    r.buchi_states = static_cast<uint64_t>(bench.neg_buchi.num_states);
    r.product_states_explored = (cert.verdict == northstar::oracle::LtlVerdict::SATISFIED)
                                    ? rep.reachable_states_checked
                                    : (rep.lasso_prefix_len + rep.lasso_cycle_len);
    r.transitions_checked = rep.transitions_checked;
    r.scc_count = rep.scc_count;
    r.lasso_prefix_len = rep.lasso_prefix_len;
    r.lasso_cycle_len = rep.lasso_cycle_len;
    r.certificate = std::move(cert);
    return r;
}

} // namespace northstar::ltl_verify

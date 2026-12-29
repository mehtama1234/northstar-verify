#pragma once

#include "../oracle/drat_checker.hpp"
#include "../oracle/maxsat_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "v4_cdcl_inproc.hpp"
#include "v5_smt_bv.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::consensus {

struct RaftBmcResult {
    oracle::RaftConfig cfg;
    int bound_k = 0;
    oracle::SolveStatus status = oracle::SolveStatus::UNKNOWN;
    bool certified = false; // DRAT-verified if UNSAT; CNF + Raft-FSM-simulation verified if SAT
    int cnf_vars = 0;
    std::size_t cnf_clauses = 0;
    uint64_t conflicts = 0;
    uint64_t drat_steps = 0;
    uint64_t drat_deletions = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::vector<oracle::RaftState> trace;
    std::vector<oracle::RaftAction> actions;
};

namespace detail_raft_bmc {

inline bool model_lit(const std::vector<int>& model, int lit) {
    int var = std::abs(lit);
    int val = model[static_cast<std::size_t>(var)];
    return (lit > 0) ? (val == 1) : (val == 0);
}

// Encodes At-Most-One(lits) using Sinz sequential counter (linear size O(n)).
inline void encode_at_most_one(smt::detail_bv::BitBlaster& bb, const std::vector<int>& lits) {
    if (lits.size() <= 1) return;
    if (lits.size() <= 4) {
        for (std::size_t i = 0; i < lits.size(); ++i) {
            for (std::size_t j = i + 1; j < lits.size(); ++j) {
                bb.add_clause({-lits[i], -lits[j]});
            }
        }
        return;
    }
    const std::size_t n = lits.size();
    std::vector<int> s(n - 1);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        s[i] = bb.new_var();
    }
    bb.add_clause({-lits[0], s[0]});
    for (std::size_t i = 1; i + 1 < n; ++i) {
        bb.add_clause({-lits[i], s[i]});
        bb.add_clause({-s[i - 1], s[i]});
        bb.add_clause({-lits[i], -s[i - 1]});
    }
    bb.add_clause({-lits[n - 1], -s[n - 2]});
}

// Encodes Exactly-One(lits).
inline void encode_exactly_one(smt::detail_bv::BitBlaster& bb, const std::vector<int>& lits) {
    // At least one:
    std::vector<int> alo;
    alo.reserve(lits.size());
    for (int l : lits) {
        if (l == bb.const_true()) {
            alo.clear();
            break;
        }
        if (l != bb.const_false()) {
            alo.push_back(l);
        }
    }
    if (!alo.empty()) {
        bb.cnf.clauses.push_back(std::move(alo));
    }
    encode_at_most_one(bb, lits);
}

// Returns a literal that is TRUE iff at least `q` literals in `bits` are TRUE.
inline int mk_at_least_q(smt::detail_bv::BitBlaster& bb, const std::vector<int>& bits, int q) {
    if (q <= 0) return bb.const_true();
    if (static_cast<int>(bits.size()) < q) return bb.const_false();
    // DP over prefix: dp[j] = (count of true bits in prefix >= j), for j = 1..q.
    std::vector<int> dp(static_cast<std::size_t>(q + 1), bb.const_false());
    dp[0] = bb.const_true();
    for (int b : bits) {
        std::vector<int> next_dp = dp;
        for (int j = 1; j <= q; ++j) {
            next_dp[static_cast<std::size_t>(j)] =
                bb.mk_or(dp[static_cast<std::size_t>(j)],
                         bb.mk_and(dp[static_cast<std::size_t>(j - 1)], b));
        }
        dp = std::move(next_dp);
    }
    return dp[static_cast<std::size_t>(q)];
}

struct StepStateVars {
    std::vector<int> role_f;
    std::vector<int> role_c;
    std::vector<int> role_l;
    std::vector<std::vector<int>> term_eq;                 // [node][0..max_term]
    std::vector<std::vector<int>> req_sent;                // [cand][0..max_term]
    std::vector<std::vector<std::vector<int>>> voted;      // [voter][cand][0..max_term]
    std::vector<std::vector<std::vector<int>>> delivered;  // [voter][cand][0..max_term]
};

struct ActionLit {
    oracle::RaftAction act;
    int lit = 0;
};

} // namespace detail_raft_bmc

// Unrolls the Raft Leader Election protocol to exact bound `k` and checks whether
// Election Safety (at most 1 leader per term) can be violated within steps 0..k.
inline RaftBmcResult check_raft_consensus_bmc(const oracle::RaftConfig& cfg,
                                              int k,
                                              double timeout_ms = 15000.0) {
    RaftBmcResult out;
    out.cfg = cfg;
    out.bound_k = k;

    if (!oracle::validate_raft_config(cfg) || k < 0) {
        return out;
    }

    const int N = cfg.num_nodes;
    const int Q = cfg.quorum_size;
    const int Tmax = cfg.max_term;

    smt::detail_bv::BitBlaster bb;

    auto alloc_state = [&]() -> detail_raft_bmc::StepStateVars {
        detail_raft_bmc::StepStateVars st;
        st.role_f.assign(static_cast<std::size_t>(N), bb.const_false());
        st.role_c.assign(static_cast<std::size_t>(N), bb.const_false());
        st.role_l.assign(static_cast<std::size_t>(N), bb.const_false());
        st.term_eq.assign(static_cast<std::size_t>(N),
                          std::vector<int>(static_cast<std::size_t>(Tmax + 1), bb.const_false()));
        st.req_sent.assign(static_cast<std::size_t>(N),
                           std::vector<int>(static_cast<std::size_t>(Tmax + 1), bb.const_false()));
        st.voted.assign(static_cast<std::size_t>(N),
                        std::vector<std::vector<int>>(
                            static_cast<std::size_t>(N),
                            std::vector<int>(static_cast<std::size_t>(Tmax + 1), bb.const_false())));
        st.delivered.assign(static_cast<std::size_t>(N),
                            std::vector<std::vector<int>>(
                                static_cast<std::size_t>(N),
                                std::vector<int>(static_cast<std::size_t>(Tmax + 1), bb.const_false())));
        return st;
    };

    std::vector<detail_raft_bmc::StepStateVars> states(static_cast<std::size_t>(k + 1));
    std::vector<std::vector<detail_raft_bmc::ActionLit>> step_actions(static_cast<std::size_t>(k));

    // Step 0: Initial state (all FOLLOWER, term 0, no messages).
    states[0] = alloc_state();
    for (int i = 0; i < N; ++i) {
        states[0].role_f[static_cast<std::size_t>(i)] = bb.const_true();
        states[0].term_eq[static_cast<std::size_t>(i)][0] = bb.const_true();
    }

    // Unroll transitions t = 0 .. k-1.
    for (int step = 0; step < k; ++step) {
        const auto& cur = states[static_cast<std::size_t>(step)];
        auto& nxt = states[static_cast<std::size_t>(step + 1)];
        nxt = alloc_state();

        auto& acts = step_actions[static_cast<std::size_t>(step)];
        std::vector<int> all_act_lits;

        // 1. NOOP_DROP
        {
            int l = bb.new_var();
            acts.push_back({{oracle::RaftEventType::NOOP_DROP, 0, 0, 0}, l});
            all_act_lits.push_back(l);
        }

        // 2. START_ELECTION(c)
        std::vector<int> act_start(static_cast<std::size_t>(N), bb.const_false());
        for (int c = 0; c < N; ++c) {
            int l = bb.new_var();
            act_start[static_cast<std::size_t>(c)] = l;
            acts.push_back({{oracle::RaftEventType::START_ELECTION, c, 0, 0}, l});
            all_act_lits.push_back(l);

            // Precondition: cur.term[c] < Tmax (i.e. !term_eq[c][Tmax])
            bb.add_clause({-l, -cur.term_eq[static_cast<std::size_t>(c)][static_cast<std::size_t>(Tmax)]});
            // Precondition: c has not voted in new_t = cur.term[c] + 1
            for (int tm = 0; tm < Tmax; ++tm) {
                int new_t = tm + 1;
                for (int other = 0; other < N; ++other) {
                    bb.add_clause({
                        -l,
                        -cur.term_eq[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)],
                        -cur.voted[static_cast<std::size_t>(c)][static_cast<std::size_t>(other)]
                                  [static_cast<std::size_t>(new_t)]
                    });
                }
            }
        }

        // 3. GRANT_VOTE(actor=c, target=v, term=tm)
        std::vector<std::vector<std::vector<int>>> act_grant(
            static_cast<std::size_t>(N),
            std::vector<std::vector<int>>(
                static_cast<std::size_t>(N),
                std::vector<int>(static_cast<std::size_t>(Tmax + 1), bb.const_false())));
        for (int c = 0; c < N; ++c) {
            for (int v = 0; v < N; ++v) {
                for (int tm = 1; tm <= Tmax; ++tm) {
                    int l = bb.new_var();
                    act_grant[static_cast<std::size_t>(c)][static_cast<std::size_t>(v)]
                             [static_cast<std::size_t>(tm)] = l;
                    acts.push_back({{oracle::RaftEventType::GRANT_VOTE, c, v, tm}, l});
                    all_act_lits.push_back(l);

                    // Precondition 1: req_sent[c][tm] must be true
                    bb.add_clause({-l, cur.req_sent[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)]});
                    // Precondition 2: cur.term[v] <= tm
                    for (int higher = tm + 1; higher <= Tmax; ++higher) {
                        bb.add_clause({-l, -cur.term_eq[static_cast<std::size_t>(v)][static_cast<std::size_t>(higher)]});
                    }
                    // Precondition 3: v has not voted for another candidate in term tm
                    for (int other = 0; other < N; ++other) {
                        if (other == c) continue;
                        bb.add_clause({
                            -l,
                            -cur.voted[static_cast<std::size_t>(v)][static_cast<std::size_t>(other)]
                                      [static_cast<std::size_t>(tm)]
                        });
                    }
                }
            }
        }

        // 4. DELIVER_VOTE(actor=c, target=v)
        std::vector<std::vector<int>> act_deliver(
            static_cast<std::size_t>(N),
            std::vector<int>(static_cast<std::size_t>(N), bb.const_false()));
        for (int c = 0; c < N; ++c) {
            for (int v = 0; v < N; ++v) {
                int l = bb.new_var();
                act_deliver[static_cast<std::size_t>(c)][static_cast<std::size_t>(v)] = l;
                acts.push_back({{oracle::RaftEventType::DELIVER_VOTE, c, v, 0}, l});
                all_act_lits.push_back(l);

                // Precondition 1: c is CANDIDATE and term[c] >= 1
                bb.add_clause({-l, cur.role_c[static_cast<std::size_t>(c)]});
                bb.add_clause({-l, -cur.term_eq[static_cast<std::size_t>(c)][0]});
                // Precondition 2: if term[c] == tm, then voted[v][c][tm] must be true
                for (int tm = 1; tm <= Tmax; ++tm) {
                    bb.add_clause({
                        -l,
                        -cur.term_eq[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)],
                        cur.voted[static_cast<std::size_t>(v)][static_cast<std::size_t>(c)]
                                 [static_cast<std::size_t>(tm)]
                    });
                }
            }
        }

        // Exactly one action fires per step.
        detail_raft_bmc::encode_exactly_one(bb, all_act_lits);

        // Next-state equations for req_sent, voted, delivered.
        for (int c = 0; c < N; ++c) {
            for (int tm = 1; tm <= Tmax; ++tm) {
                int start_into_tm = bb.mk_and(
                    act_start[static_cast<std::size_t>(c)],
                    cur.term_eq[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm - 1)]);
                nxt.req_sent[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)] =
                    bb.mk_or(cur.req_sent[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)],
                             start_into_tm);

                for (int v = 0; v < N; ++v) {
                    int v_vote = bb.mk_or(
                        cur.voted[static_cast<std::size_t>(v)][static_cast<std::size_t>(c)]
                                 [static_cast<std::size_t>(tm)],
                        act_grant[static_cast<std::size_t>(c)][static_cast<std::size_t>(v)]
                                 [static_cast<std::size_t>(tm)]);
                    if (v == c) {
                        v_vote = bb.mk_or(v_vote, start_into_tm);
                    }
                    nxt.voted[static_cast<std::size_t>(v)][static_cast<std::size_t>(c)]
                             [static_cast<std::size_t>(tm)] = v_vote;

                    int deliv_now = bb.mk_and(
                        act_deliver[static_cast<std::size_t>(c)][static_cast<std::size_t>(v)],
                        cur.term_eq[static_cast<std::size_t>(c)][static_cast<std::size_t>(tm)]);
                    int v_deliv = bb.mk_or(
                        cur.delivered[static_cast<std::size_t>(v)][static_cast<std::size_t>(c)]
                                     [static_cast<std::size_t>(tm)],
                        deliv_now);
                    if (v == c) {
                        v_deliv = bb.mk_or(v_deliv, start_into_tm);
                    }
                    nxt.delivered[static_cast<std::size_t>(v)][static_cast<std::size_t>(c)]
                                 [static_cast<std::size_t>(tm)] = v_deliv;
                }
            }
        }

        // Next-state equations for term_eq[i][tm] and role[i].
        for (int i = 0; i < N; ++i) {
            const std::size_t ui = static_cast<std::size_t>(i);
            // Check if node i steps up due to GRANT_VOTE(_, i, tm) with cur.term[i] < tm.
            std::vector<int> step_up_to(static_cast<std::size_t>(Tmax + 1), bb.const_false());
            int any_step_up = bb.const_false();
            for (int tm = 1; tm <= Tmax; ++tm) {
                int any_grant_to_i_tm = bb.const_false();
                for (int c = 0; c < N; ++c) {
                    any_grant_to_i_tm = bb.mk_or(
                        any_grant_to_i_tm,
                        act_grant[static_cast<std::size_t>(c)][ui][static_cast<std::size_t>(tm)]);
                }
                int cur_lt_tm = bb.const_false();
                for (int prev = 0; prev < tm; ++prev) {
                    cur_lt_tm = bb.mk_or(cur_lt_tm, cur.term_eq[ui][static_cast<std::size_t>(prev)]);
                }
                step_up_to[static_cast<std::size_t>(tm)] = bb.mk_and(any_grant_to_i_tm, cur_lt_tm);
                any_step_up = bb.mk_or(any_step_up, step_up_to[static_cast<std::size_t>(tm)]);
            }

            int term_changed = bb.mk_or(act_start[ui], any_step_up);

            for (int tm = 0; tm <= Tmax; ++tm) {
                int keep = bb.mk_and(cur.term_eq[ui][static_cast<std::size_t>(tm)], -term_changed);
                int set_start = (tm > 0)
                                    ? bb.mk_and(act_start[ui],
                                                cur.term_eq[ui][static_cast<std::size_t>(tm - 1)])
                                    : bb.const_false();
                nxt.term_eq[ui][static_cast<std::size_t>(tm)] =
                    bb.mk_or(keep, bb.mk_or(set_start, step_up_to[static_cast<std::size_t>(tm)]));
            }

            // Check if node i becomes LEADER via DELIVER_VOTE(i, _).
            int any_deliv_to_i = bb.const_false();
            for (int v = 0; v < N; ++v) {
                any_deliv_to_i = bb.mk_or(any_deliv_to_i, act_deliver[ui][static_cast<std::size_t>(v)]);
            }
            int reached_quorum = bb.const_false();
            for (int tm = 1; tm <= Tmax; ++tm) {
                std::vector<int> vote_bits(static_cast<std::size_t>(N));
                for (int v = 0; v < N; ++v) {
                    vote_bits[static_cast<std::size_t>(v)] =
                        nxt.delivered[static_cast<std::size_t>(v)][ui][static_cast<std::size_t>(tm)];
                }
                int q_tm = detail_raft_bmc::mk_at_least_q(bb, vote_bits, Q);
                reached_quorum = bb.mk_or(
                    reached_quorum,
                    bb.mk_and(cur.term_eq[ui][static_cast<std::size_t>(tm)], q_tm));
            }
            int win_by_deliver = bb.mk_and(any_deliv_to_i, reached_quorum);

            // Role transitions:
            //   - START_ELECTION(i): LEADER if Q <= 1 else CANDIDATE
            //   - any_step_up: FOLLOWER
            //   - win_by_deliver: LEADER
            //   - otherwise: keep current role
            int role_changed = bb.mk_or(act_start[ui], bb.mk_or(any_step_up, win_by_deliver));

            nxt.role_f[ui] = bb.mk_or(
                any_step_up,
                bb.mk_and(cur.role_f[ui], -role_changed));

            int start_cand = (Q <= 1) ? bb.const_false() : act_start[ui];
            int start_lead = (Q <= 1) ? act_start[ui] : bb.const_false();

            nxt.role_c[ui] = bb.mk_or(
                start_cand,
                bb.mk_and(cur.role_c[ui], -role_changed));

            nxt.role_l[ui] = bb.mk_or(
                bb.mk_or(start_lead, win_by_deliver),
                bb.mk_and(cur.role_l[ui], -role_changed));
        }
    }

    // Assert Election Safety violation at SOME step s in 0..k:
    //   exists i < j, tm in 1..Tmax: role_l[i] /\ role_l[j] /\ term_eq[i][tm] /\ term_eq[j][tm]
    // To guarantee shortest counterexample when SAT at bound k, we assert violation at step k
    // and safe at all steps 0..k-1!
    for (int step = 0; step < k; ++step) {
        const auto& st = states[static_cast<std::size_t>(step)];
        for (int i = 0; i < N; ++i) {
            for (int j = i + 1; j < N; ++j) {
                for (int tm = 1; tm <= Tmax; ++tm) {
                    bb.add_clause({
                        -st.role_l[static_cast<std::size_t>(i)],
                        -st.role_l[static_cast<std::size_t>(j)],
                        -st.term_eq[static_cast<std::size_t>(i)][static_cast<std::size_t>(tm)],
                        -st.term_eq[static_cast<std::size_t>(j)][static_cast<std::size_t>(tm)]
                    });
                }
            }
        }
    }

    int viol_k = bb.const_false();
    const auto& sk = states[static_cast<std::size_t>(k)];
    for (int i = 0; i < N; ++i) {
        for (int j = i + 1; j < N; ++j) {
            for (int tm = 1; tm <= Tmax; ++tm) {
                int both_l = bb.mk_and(sk.role_l[static_cast<std::size_t>(i)],
                                       sk.role_l[static_cast<std::size_t>(j)]);
                int same_t = bb.mk_and(sk.term_eq[static_cast<std::size_t>(i)][static_cast<std::size_t>(tm)],
                                       sk.term_eq[static_cast<std::size_t>(j)][static_cast<std::size_t>(tm)]);
                viol_k = bb.mk_or(viol_k, bb.mk_and(both_l, same_t));
            }
        }
    }
    bb.add_clause({viol_k});

    out.cnf_vars = bb.cnf.num_vars;
    out.cnf_clauses = bb.cnf.clauses.size();

    solvers::SolverV4Config scfg;
    scfg.emit_drat_proof = true;
    auto res = solvers::solve_v4_cdcl_inproc(bb.cnf, scfg, timeout_ms);
    out.status = res.status;
    out.conflicts = res.conflicts;
    out.solve_ms = res.solve_ms;

    auto vstart = std::chrono::steady_clock::now();
    if (res.status == oracle::SolveStatus::UNSAT) {
        oracle::DratCheckStats stats;
        out.certified = oracle::verify_drat_proof(bb.cnf, res.drat_proof, &stats);
        out.drat_steps = stats.total_steps;
        out.drat_deletions = stats.deletions;
    } else if (res.status == oracle::SolveStatus::SAT) {
        bool cnf_ok = oracle::verify_sat_model(bb.cnf, res.model);
        out.trace.resize(static_cast<std::size_t>(k + 1));
        out.actions.resize(static_cast<std::size_t>(k));

        for (int step = 0; step <= k; ++step) {
            const auto& sv = states[static_cast<std::size_t>(step)];
            auto& rs = out.trace[static_cast<std::size_t>(step)];
            rs = oracle::initial_raft_state(cfg);
            for (int i = 0; i < N; ++i) {
                const std::size_t ui = static_cast<std::size_t>(i);
                if (detail_raft_bmc::model_lit(res.model, sv.role_l[ui])) {
                    rs.role[ui] = oracle::RaftRole::LEADER;
                } else if (detail_raft_bmc::model_lit(res.model, sv.role_c[ui])) {
                    rs.role[ui] = oracle::RaftRole::CANDIDATE;
                } else {
                    rs.role[ui] = oracle::RaftRole::FOLLOWER;
                }
                for (int tm = 0; tm <= Tmax; ++tm) {
                    if (detail_raft_bmc::model_lit(res.model, sv.term_eq[ui][static_cast<std::size_t>(tm)])) {
                        rs.term[ui] = static_cast<uint8_t>(tm);
                        break;
                    }
                }
                for (int tm = 1; tm <= Tmax; ++tm) {
                    rs.req_sent[ui][static_cast<std::size_t>(tm)] =
                        detail_raft_bmc::model_lit(res.model, sv.req_sent[ui][static_cast<std::size_t>(tm)]) ? 1 : 0;
                    for (int c = 0; c < N; ++c) {
                        const std::size_t uc = static_cast<std::size_t>(c);
                        rs.voted_in_term[ui][uc][static_cast<std::size_t>(tm)] =
                            detail_raft_bmc::model_lit(res.model, sv.voted[ui][uc][static_cast<std::size_t>(tm)]) ? 1 : 0;
                        rs.vote_delivered[ui][uc][static_cast<std::size_t>(tm)] =
                            detail_raft_bmc::model_lit(res.model, sv.delivered[ui][uc][static_cast<std::size_t>(tm)]) ? 1 : 0;
                    }
                }
            }
        }

        for (int step = 0; step < k; ++step) {
            for (const auto& al : step_actions[static_cast<std::size_t>(step)]) {
                if (detail_raft_bmc::model_lit(res.model, al.lit)) {
                    out.actions[static_cast<std::size_t>(step)] = al.act;
                    break;
                }
            }
        }

        bool sim_ok = oracle::verify_raft_counterexample(cfg, out.trace, out.actions);
        out.certified = cnf_ok && sim_ok;
    }
    out.verify_ms = solvers::elapsed_ms(vstart);
    return out;
}

} // namespace northstar::consensus

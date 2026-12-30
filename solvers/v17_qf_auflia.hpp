#pragma once

#include "../oracle/auflia_fp_oracle.hpp"
#include "v16_certified_lia_bnb.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace northstar::auflia {

using northstar::lia::LiaSolveResult;
using northstar::lia::LiaStatus;
using northstar::lia::solve_and_certify_lia;
using northstar::oracle::AufliaEq;
using northstar::oracle::AufliaEqRule;
using northstar::oracle::AufliaEqStep;
using northstar::oracle::AufliaInstance;
using northstar::oracle::AufliaLinConstr;
using northstar::oracle::AufliaNodeKind;
using northstar::oracle::AufliaProofNode;
using northstar::oracle::AufliaSatModel;
using northstar::oracle::AufliaSatVerifyResult;
using northstar::oracle::AufliaTerm;
using northstar::oracle::AufliaTermKind;
using northstar::oracle::AufliaUnsatProof;
using northstar::oracle::AufliaUnsatVerifyResult;
using northstar::oracle::LraInstance;
using northstar::oracle::verify_auflia_sat_model;
using northstar::oracle::verify_auflia_unsat_proof;

enum class AufliaStatus {
    SAT,
    UNSAT,
    UNKNOWN
};

inline const char* auflia_status_str(AufliaStatus s) {
    switch (s) {
        case AufliaStatus::SAT: return "SAT";
        case AufliaStatus::UNSAT: return "UNSAT";
        case AufliaStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct AufliaSolveResult {
    std::string name;
    std::string domain;
    AufliaStatus status = AufliaStatus::UNKNOWN;
    bool certified = false;
    int num_terms = 0;
    int num_lia_constraints = 0;
    AufliaSatModel sat_model;
    AufliaUnsatProof unsat_proof;
    std::size_t proof_nodes = 0;
    std::size_t eq_steps_checked = 0;
    std::size_t mccarthy_steps_checked = 0;
    std::size_t euf_leaves_checked = 0;
    std::size_t lia_leaves_checked = 0;
    std::size_t lia_farkas_leaves_checked = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::string verify_reason;
};

struct AufliaBenchmark {
    std::string name;
    std::string domain;
    AufliaInstance inst;
    AufliaStatus expected_status = AufliaStatus::UNSAT;
};

namespace detail_v17 {

inline std::pair<int, int> ord_pair(int a, int b) {
    return (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
}

inline bool is_diseq_active(const AufliaInstance& inst,
                            const std::set<std::pair<int, int>>& active_diseqs,
                            int a,
                            int b) {
    if (a == b) return false;
    if (active_diseqs.count(ord_pair(a, b)) > 0) return true;
    const auto& ta = inst.terms[static_cast<std::size_t>(a)];
    const auto& tb = inst.terms[static_cast<std::size_t>(b)];
    return (ta.kind == AufliaTermKind::INT_CONST && tb.kind == AufliaTermKind::INT_CONST &&
            ta.const_val != tb.const_val);
}

// Local EUF + McCarthy closure with direct proof-step emission (zero forward refs).
struct ClosureEngine {
    const AufliaInstance& inst;
    const std::set<std::pair<int, int>>& active_assumed_eqs;
    const std::set<std::pair<int, int>>& active_diseqs;

    std::vector<int> parent;
    // Adjacency list for proof forest: adj[u] holds (v, step_idx_proving_u_eq_v_or_v_eq_u)
    std::vector<std::vector<std::pair<int, int>>> adj;
    std::vector<AufliaEqStep> steps;
    std::map<std::pair<int, int>, int> step_cache;

    ClosureEngine(const AufliaInstance& inst_,
                  const std::set<std::pair<int, int>>& assumed_,
                  const std::set<std::pair<int, int>>& diseqs_)
        : inst(inst_),
          active_assumed_eqs(assumed_),
          active_diseqs(diseqs_),
          parent(inst_.terms.size()),
          adj(inst_.terms.size()) {
        for (std::size_t i = 0; i < parent.size(); ++i) {
            parent[i] = static_cast<int>(i);
        }
    }

    int find(int x) {
        while (parent[static_cast<std::size_t>(x)] != x) {
            parent[static_cast<std::size_t>(x)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(x)])];
            x = parent[static_cast<std::size_t>(x)];
        }
        return x;
    }

    int add_step(const AufliaEqStep& st) {
        auto it = step_cache.find({st.lhs, st.rhs});
        if (it != step_cache.end()) {
            return it->second;
        }
        int idx = static_cast<int>(steps.size());
        steps.push_back(st);
        step_cache[{st.lhs, st.rhs}] = idx;
        return idx;
    }

    // Emit a verified step proving u == v (assumes find(u) == find(v)).
    int prove_eq(int u, int v) {
        if (u == v) {
            return add_step({AufliaEqRule::REFL, u, u, -1, -1, {}});
        }
        auto it = step_cache.find({u, v});
        if (it != step_cache.end()) return it->second;
        auto rit = step_cache.find({v, u});
        if (rit != step_cache.end()) {
            return add_step({AufliaEqRule::SYMM, u, v, -1, -1, {rit->second}});
        }

        // BFS in proof forest from u to v.
        const int n = static_cast<int>(inst.terms.size());
        std::vector<int> prev_node(static_cast<std::size_t>(n), -1);
        std::vector<int> prev_step(static_cast<std::size_t>(n), -1);
        std::deque<int> q;
        prev_node[static_cast<std::size_t>(u)] = u;
        q.push_back(u);
        while (!q.empty()) {
            int cur = q.front();
            q.pop_front();
            if (cur == v) break;
            for (const auto& [nxt, sidx] : adj[static_cast<std::size_t>(cur)]) {
                if (prev_node[static_cast<std::size_t>(nxt)] == -1) {
                    prev_node[static_cast<std::size_t>(nxt)] = cur;
                    prev_step[static_cast<std::size_t>(nxt)] = sidx;
                    q.push_back(nxt);
                }
            }
        }

        // Reconstruct path u -> ... -> v.
        std::vector<std::pair<int, int>> path_edges; // (target, edge_step_idx)
        int cur = v;
        while (cur != u) {
            path_edges.push_back({cur, prev_step[static_cast<std::size_t>(cur)]});
            cur = prev_node[static_cast<std::size_t>(cur)];
        }
        std::reverse(path_edges.begin(), path_edges.end());

        int acc_step = -1;
        int prev_v = u;
        for (const auto& [next_v, sidx] : path_edges) {
            int oriented = sidx;
            if (steps[static_cast<std::size_t>(sidx)].lhs != prev_v ||
                steps[static_cast<std::size_t>(sidx)].rhs != next_v) {
                oriented = add_step({AufliaEqRule::SYMM, prev_v, next_v, -1, -1, {sidx}});
            }
            if (acc_step == -1) {
                acc_step = oriented;
            } else {
                acc_step = add_step({AufliaEqRule::TRANS, u, next_v, -1, -1, {acc_step, oriented}});
            }
            prev_v = next_v;
        }
        return acc_step;
    }

    bool merge_with_step(int u, int v, int step_idx) {
        int ru = find(u);
        int rv = find(v);
        if (ru == rv) return false;
        parent[static_cast<std::size_t>(rv)] = ru;
        adj[static_cast<std::size_t>(u)].push_back({v, step_idx});
        adj[static_cast<std::size_t>(v)].push_back({u, step_idx});
        return true;
    }

    void run_closure() {
        // 1. Assert base equalities.
        for (std::size_t i = 0; i < inst.equalities.size(); ++i) {
            const auto& eq = inst.equalities[i];
            if (find(eq.lhs) != find(eq.rhs)) {
                int s = add_step({AufliaEqRule::AXIOM_EQ, eq.lhs, eq.rhs, static_cast<int>(i), -1, {}});
                merge_with_step(eq.lhs, eq.rhs, s);
            }
        }
        // 2. Assert path-assumed equalities.
        for (const auto& p : active_assumed_eqs) {
            if (find(p.first) != find(p.second)) {
                int s = add_step({AufliaEqRule::ASSUMED_EQ, p.first, p.second, -1, -1, {}});
                merge_with_step(p.first, p.second, s);
            }
        }

        // 3. Fixpoint: Congruence Closure + McCarthy ROW1 + McCarthy ROW2.
        const int n = static_cast<int>(inst.terms.size());
        bool changed = true;
        while (changed) {
            changed = false;

            // 3a. Congruence for UF_APP, SELECT, STORE.
            for (int i = 0; i < n; ++i) {
                const auto& ti = inst.terms[static_cast<std::size_t>(i)];
                if (ti.kind != AufliaTermKind::UF_APP &&
                    ti.kind != AufliaTermKind::SELECT &&
                    ti.kind != AufliaTermKind::STORE) {
                    continue;
                }
                for (int j = i + 1; j < n; ++j) {
                    if (find(i) == find(j)) continue;
                    const auto& tj = inst.terms[static_cast<std::size_t>(j)];
                    if (ti.kind != tj.kind) continue;
                    if (ti.kind == AufliaTermKind::UF_APP && ti.symbol != tj.symbol) continue;
                    if (ti.args.size() != tj.args.size()) continue;
                    bool args_eq = true;
                    for (std::size_t k = 0; k < ti.args.size(); ++k) {
                        if (find(ti.args[k]) != find(tj.args[k])) {
                            args_eq = false;
                            break;
                        }
                    }
                    if (args_eq) {
                        std::vector<int> prems;
                        prems.reserve(ti.args.size());
                        for (std::size_t k = 0; k < ti.args.size(); ++k) {
                            prems.push_back(prove_eq(ti.args[k], tj.args[k]));
                        }
                        int s = add_step({AufliaEqRule::CONG, i, j, -1, -1, std::move(prems)});
                        if (merge_with_step(i, j, s)) changed = true;
                    }
                }
            }

            // 3b. McCarthy ROW1: sel = select(arr, j), st = store(a, i, v)
            //     if find(arr) == find(st) and find(i) == find(j) -> sel == v
            for (int sel = 0; sel < n; ++sel) {
                const auto& tsel = inst.terms[static_cast<std::size_t>(sel)];
                if (tsel.kind != AufliaTermKind::SELECT) continue;
                for (int st = 0; st < n; ++st) {
                    const auto& tst = inst.terms[static_cast<std::size_t>(st)];
                    if (tst.kind != AufliaTermKind::STORE) continue;
                    if (find(tsel.args[0]) != find(st)) continue;
                    if (find(tst.args[1]) == find(tsel.args[1])) {
                        int val_term = tst.args[2];
                        if (find(sel) != find(val_term)) {
                            int p_arr = prove_eq(tsel.args[0], st);
                            int p_idx = prove_eq(tst.args[1], tsel.args[1]);
                            int s = add_step({AufliaEqRule::MCCARTHY_ROW1, sel, val_term, -1, st, {p_arr, p_idx}});
                            if (merge_with_step(sel, val_term, s)) changed = true;
                        }
                    }
                }
            }

            // 3c. McCarthy ROW2: sel1 = select(arr1, j1), sel2 = select(a, j2), st = store(a, i, v)
            //     if find(arr1) == find(st), find(j1) == find(j2), and i != j1 (or i != j2) active -> sel1 == sel2
            for (int sel1 = 0; sel1 < n; ++sel1) {
                const auto& ts1 = inst.terms[static_cast<std::size_t>(sel1)];
                if (ts1.kind != AufliaTermKind::SELECT) continue;
                for (int st = 0; st < n; ++st) {
                    const auto& tst = inst.terms[static_cast<std::size_t>(st)];
                    if (tst.kind != AufliaTermKind::STORE) continue;
                    if (find(ts1.args[0]) != find(st)) continue;
                    int base_a = tst.args[0];
                    int write_i = tst.args[1];
                    for (int sel2 = 0; sel2 < n; ++sel2) {
                        if (sel1 == sel2 || find(sel1) == find(sel2)) continue;
                        const auto& ts2 = inst.terms[static_cast<std::size_t>(sel2)];
                        if (ts2.kind != AufliaTermKind::SELECT) continue;
                        if (ts2.args[0] != base_a) continue;
                        if (find(ts1.args[1]) != find(ts2.args[1])) continue;
                        if (!is_diseq_active(inst, active_diseqs, write_i, ts1.args[1]) &&
                            !is_diseq_active(inst, active_diseqs, write_i, ts2.args[1])) {
                            continue;
                        }
                        int p_arr = prove_eq(ts1.args[0], st);
                        int p_j = prove_eq(ts1.args[1], ts2.args[1]);
                        int s = add_step({AufliaEqRule::MCCARTHY_ROW2, sel1, sel2, -1, st, {p_arr, p_j}});
                        if (merge_with_step(sel1, sel2, s)) changed = true;
                    }
                }
            }
        }
    }
};

} // namespace detail_v17

// Certified QF_AUFLIA Nelson-Oppen Theory-Combination Solver.
inline AufliaSolveResult solve_and_certify_auflia(const std::string& name,
                                                  const std::string& domain,
                                                  const AufliaInstance& inst,
                                                  std::size_t max_nodes = 256,
                                                  std::size_t max_depth = 12) {
    auto t0 = std::chrono::steady_clock::now();
    AufliaSolveResult out;
    out.name = name;
    out.domain = domain;
    out.num_terms = static_cast<int>(inst.terms.size());
    out.num_lia_constraints = static_cast<int>(inst.lia_constraints.size());

    std::string val_err;
    if (!northstar::oracle::detail_v7::validate_auflia_instance(inst, val_err)) {
        out.status = AufliaStatus::UNKNOWN;
        out.verify_reason = val_err;
        return out;
    }

    const int n_terms = out.num_terms;
    std::vector<int> term_to_lia_col(static_cast<std::size_t>(n_terms), -1);
    int num_lia_cols = 0;
    for (int i = 0; i < n_terms; ++i) {
        if (inst.terms[static_cast<std::size_t>(i)].is_int()) {
            term_to_lia_col[static_cast<std::size_t>(i)] = num_lia_cols++;
        }
    }
    if (num_lia_cols == 0) num_lia_cols = 1;

    std::set<std::pair<int, int>> active_assumed_eqs;
    std::set<std::pair<int, int>> active_diseqs;
    for (const auto& dq : inst.disequalities) {
        active_diseqs.insert(detail_v17::ord_pair(dq.lhs, dq.rhs));
    }
    std::vector<std::pair<std::vector<double>, double>> extra_lia_rows;

    AufliaUnsatProof proof;
    AufliaSatModel found_model;
    bool found_sat = false;
    bool aborted = false;

    auto build_leaf_lra = [&](const std::vector<AufliaEqStep>& eq_steps) -> LraInstance {
        LraInstance lra;
        lra.num_vars = num_lia_cols;
        auto push_row = [&](std::vector<double> row, double rhs) {
            lra.A.push_back(std::move(row));
            lra.b.push_back(rhs);
        };
        auto push_eq_cols = [&](int c1, int c2) {
            if (c1 == c2) return;
            std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
            r1[static_cast<std::size_t>(c1)] = 1.0;
            r1[static_cast<std::size_t>(c2)] = -1.0;
            push_row(std::move(r1), 0.0);
            std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
            r2[static_cast<std::size_t>(c1)] = -1.0;
            r2[static_cast<std::size_t>(c2)] = 1.0;
            push_row(std::move(r2), 0.0);
        };

        for (const auto& lc : inst.lia_constraints) {
            std::vector<double> row(static_cast<std::size_t>(num_lia_cols), 0.0);
            for (std::size_t k = 0; k < lc.term_ids.size(); ++k) {
                int c = term_to_lia_col[static_cast<std::size_t>(lc.term_ids[k])];
                row[static_cast<std::size_t>(c)] += static_cast<double>(lc.coeffs[k]);
            }
            push_row(std::move(row), static_cast<double>(lc.rhs));
        }

        std::map<int, int> first_var_col;
        for (int t_id = 0; t_id < n_terms; ++t_id) {
            const auto& t = inst.terms[static_cast<std::size_t>(t_id)];
            if (t.kind == AufliaTermKind::INT_CONST) {
                int c = term_to_lia_col[static_cast<std::size_t>(t_id)];
                std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
                r1[static_cast<std::size_t>(c)] = 1.0;
                push_row(std::move(r1), static_cast<double>(t.const_val));
                std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
                r2[static_cast<std::size_t>(c)] = -1.0;
                push_row(std::move(r2), -static_cast<double>(t.const_val));
            } else if (t.kind == AufliaTermKind::INT_VAR) {
                int c = term_to_lia_col[static_cast<std::size_t>(t_id)];
                auto it = first_var_col.find(t.int_var_idx);
                if (it == first_var_col.end()) {
                    first_var_col[t.int_var_idx] = c;
                } else {
                    push_eq_cols(it->second, c);
                }
            }
        }

        for (const auto& eq : inst.equalities) {
            if (inst.terms[static_cast<std::size_t>(eq.lhs)].is_int()) {
                push_eq_cols(term_to_lia_col[static_cast<std::size_t>(eq.lhs)],
                             term_to_lia_col[static_cast<std::size_t>(eq.rhs)]);
            }
        }

        for (const auto& er : extra_lia_rows) {
            push_row(er.first, er.second);
        }

        for (const auto& st : eq_steps) {
            if (inst.terms[static_cast<std::size_t>(st.lhs)].is_int() &&
                inst.terms[static_cast<std::size_t>(st.rhs)].is_int() &&
                st.lhs != st.rhs) {
                push_eq_cols(term_to_lia_col[static_cast<std::size_t>(st.lhs)],
                             term_to_lia_col[static_cast<std::size_t>(st.rhs)]);
            }
        }
        return lra;
    };

    auto try_build_sat_model = [&](const std::vector<int64_t>& lia_x,
                                   AufliaSatModel& cand) -> bool {
        cand.term_int_val.assign(static_cast<std::size_t>(n_terms), 0);
        cand.base_array_default.clear();
        cand.base_array_map.clear();
        for (int i = 0; i < n_terms; ++i) {
            if (inst.terms[static_cast<std::size_t>(i)].is_int()) {
                cand.term_int_val[static_cast<std::size_t>(i)] =
                    lia_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(i)])];
            } else if (inst.terms[static_cast<std::size_t>(i)].kind == AufliaTermKind::ARRAY_VAR) {
                cand.base_array_default[i] = 0;
            }
        }
        // Populate base_array_map from SELECT terms that read through to a base ARRAY_VAR.
        for (int i = 0; i < n_terms; ++i) {
            const auto& t = inst.terms[static_cast<std::size_t>(i)];
            if (t.kind != AufliaTermKind::SELECT) continue;
            int64_t idx = cand.term_int_val[static_cast<std::size_t>(t.args[1])];
            int cur = t.args[0];
            bool shadowed = false;
            while (inst.terms[static_cast<std::size_t>(cur)].kind == AufliaTermKind::STORE) {
                const auto& st = inst.terms[static_cast<std::size_t>(cur)];
                if (cand.term_int_val[static_cast<std::size_t>(st.args[1])] == idx) {
                    shadowed = true;
                    break;
                }
                cur = st.args[0];
            }
            if (!shadowed && inst.terms[static_cast<std::size_t>(cur)].kind == AufliaTermKind::ARRAY_VAR) {
                cand.base_array_map[cur][idx] = cand.term_int_val[static_cast<std::size_t>(i)];
            }
        }
        return verify_auflia_sat_model(inst, cand).ok;
    };

    // Recursive Nelson-Oppen / McCarthy search returning proof node index (or -1 if SAT/aborted).
    auto search = [&](auto&& self, std::size_t depth) -> int {
        if (found_sat || aborted) return -1;
        if (proof.nodes.size() >= max_nodes || depth > max_depth) {
            aborted = true;
            return -1;
        }

        // 1. Run local EUF + McCarthy closure.
        detail_v17::ClosureEngine cc(inst, active_assumed_eqs, active_diseqs);
        cc.run_closure();

        // 2. Check for EUF contradiction against any active disequality or distinct INT_CONSTs.
        for (const auto& dq : active_diseqs) {
            if (cc.find(dq.first) == cc.find(dq.second)) {
                int last_s = cc.prove_eq(dq.first, dq.second);
                AufliaProofNode leaf;
                leaf.kind = AufliaNodeKind::EUF_LEAF;
                leaf.eq_steps = std::move(cc.steps);
                // Ensure final step is literally dq.first == dq.second
                if (last_s != static_cast<int>(leaf.eq_steps.size()) - 1) {
                    AufliaEqStep dup = leaf.eq_steps[static_cast<std::size_t>(last_s)];
                    // Emit REFL+TRANS or SYMM+SYMM to make final step exact without duplicating cache
                    int rev = static_cast<int>(leaf.eq_steps.size());
                    leaf.eq_steps.push_back({AufliaEqRule::SYMM, dup.rhs, dup.lhs, -1, -1, {last_s}});
                    leaf.eq_steps.push_back({AufliaEqRule::SYMM, dup.lhs, dup.rhs, -1, -1, {rev}});
                }
                int id = static_cast<int>(proof.nodes.size());
                proof.nodes.push_back(std::move(leaf));
                return id;
            }
        }
        for (int i = 0; i < n_terms; ++i) {
            if (inst.terms[static_cast<std::size_t>(i)].kind != AufliaTermKind::INT_CONST) continue;
            for (int j = i + 1; j < n_terms; ++j) {
                if (inst.terms[static_cast<std::size_t>(j)].kind != AufliaTermKind::INT_CONST) continue;
                if (inst.terms[static_cast<std::size_t>(i)].const_val !=
                        inst.terms[static_cast<std::size_t>(j)].const_val &&
                    cc.find(i) == cc.find(j)) {
                    int last_s = cc.prove_eq(i, j);
                    AufliaProofNode leaf;
                    leaf.kind = AufliaNodeKind::EUF_LEAF;
                    leaf.eq_steps = std::move(cc.steps);
                    if (last_s != static_cast<int>(leaf.eq_steps.size()) - 1) {
                        AufliaEqStep dup = leaf.eq_steps[static_cast<std::size_t>(last_s)];
                        int rev = static_cast<int>(leaf.eq_steps.size());
                        leaf.eq_steps.push_back({AufliaEqRule::SYMM, dup.rhs, dup.lhs, -1, -1, {last_s}});
                        leaf.eq_steps.push_back({AufliaEqRule::SYMM, dup.lhs, dup.rhs, -1, -1, {rev}});
                    }
                    int id = static_cast<int>(proof.nodes.size());
                    proof.nodes.push_back(std::move(leaf));
                    return id;
                }
            }
        }

        // 3. Check LIA feasibility with all derived integer equalities from closure.
        LraInstance lra = build_leaf_lra(cc.steps);
        LiaSolveResult lia_res = solve_and_certify_lia("auflia_lia_leaf", "QF_AUFLIA", lra, 2048, 32);
        if (lia_res.status == LiaStatus::UNSAT && lia_res.certified) {
            AufliaProofNode leaf;
            leaf.kind = AufliaNodeKind::LIA_LEAF;
            leaf.eq_steps = std::move(cc.steps);
            leaf.lia_proof = std::move(lia_res.proof_tree);
            int id = static_cast<int>(proof.nodes.size());
            proof.nodes.push_back(std::move(leaf));
            return id;
        }
        if (lia_res.status != LiaStatus::SAT) {
            aborted = true;
            return -1;
        }

        // 4. LIA is SAT: try building a full certified QF_AUFLIA SAT model.
        AufliaSatModel cand;
        if (try_build_sat_model(lia_res.integer_x, cand)) {
            found_model = std::move(cand);
            found_sat = true;
            return -1;
        }

        // 5. Choose the highest-priority Nelson-Oppen / McCarthy interface split (t1, t2).
        int split_a = -1, split_b = -1;
        auto pick_if_unsplit = [&](int a, int b) -> bool {
            if (a == b) return false;
            if (!inst.terms[static_cast<std::size_t>(a)].is_int() ||
                !inst.terms[static_cast<std::size_t>(b)].is_int()) {
                return false;
            }
            if (cc.find(a) == cc.find(b)) return false;
            auto pk = detail_v17::ord_pair(a, b);
            if (active_assumed_eqs.count(pk) > 0 || active_diseqs.count(pk) > 0) return false;
            split_a = a;
            split_b = b;
            return true;
        };

        // Priority 1: Active integer disequality violated by LIA model (val[u] == val[v]).
        for (const auto& dq : active_diseqs) {
            if (inst.terms[static_cast<std::size_t>(dq.first)].is_int() &&
                inst.terms[static_cast<std::size_t>(dq.second)].is_int()) {
                int64_t va = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(dq.first)])];
                int64_t vb = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(dq.second)])];
                if (va == vb && cc.find(dq.first) != cc.find(dq.second)) {
                    split_a = dq.first;
                    split_b = dq.second;
                    break;
                }
            }
        }

        // Priority 2: McCarthy ROW1/ROW2 index pair (write_i, read_j) for select(arr, j) over store(a, i, v).
        if (split_a < 0) {
            for (int sel = 0; sel < n_terms && split_a < 0; ++sel) {
                const auto& ts = inst.terms[static_cast<std::size_t>(sel)];
                if (ts.kind != AufliaTermKind::SELECT) continue;
                for (int st = 0; st < n_terms && split_a < 0; ++st) {
                    const auto& tst = inst.terms[static_cast<std::size_t>(st)];
                    if (tst.kind != AufliaTermKind::STORE) continue;
                    if (cc.find(ts.args[0]) == cc.find(st)) {
                        pick_if_unsplit(tst.args[1], ts.args[1]);
                    }
                }
            }
        }

        // Priority 3: UF_APP or SELECT arguments that LIA equated (val[a_k] == val[b_k]) but EUF hasn't.
        if (split_a < 0) {
            for (int i = 0; i < n_terms && split_a < 0; ++i) {
                const auto& ti = inst.terms[static_cast<std::size_t>(i)];
                if (ti.kind != AufliaTermKind::UF_APP && ti.kind != AufliaTermKind::SELECT) continue;
                for (int j = i + 1; j < n_terms && split_a < 0; ++j) {
                    const auto& tj = inst.terms[static_cast<std::size_t>(j)];
                    if (ti.kind != tj.kind || ti.args.size() != tj.args.size()) continue;
                    if (ti.kind == AufliaTermKind::UF_APP && ti.symbol != tj.symbol) continue;
                    for (std::size_t k = 0; k < ti.args.size(); ++k) {
                        int a = ti.args[k];
                        int b = tj.args[k];
                        if (!inst.terms[static_cast<std::size_t>(a)].is_int()) continue;
                        int64_t va = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(a)])];
                        int64_t vb = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(b)])];
                        if (va == vb && pick_if_unsplit(a, b)) break;
                    }
                }
            }
        }

        // Priority 4: Any pair of integer terms with equal LIA values not yet equated in EUF.
        if (split_a < 0) {
            for (int i = 0; i < n_terms && split_a < 0; ++i) {
                if (!inst.terms[static_cast<std::size_t>(i)].is_int()) continue;
                int64_t vi = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(i)])];
                for (int j = i + 1; j < n_terms && split_a < 0; ++j) {
                    if (!inst.terms[static_cast<std::size_t>(j)].is_int()) continue;
                    int64_t vj = lia_res.integer_x[static_cast<std::size_t>(term_to_lia_col[static_cast<std::size_t>(j)])];
                    if (vi == vj) {
                        pick_if_unsplit(i, j);
                    }
                }
            }
        }

        if (split_a < 0) {
            aborted = true;
            return -1;
        }

        // Emit SPLIT_TRICHOTOMY(split_a, split_b) with 3 children: lt, eq, gt.
        const int c1 = term_to_lia_col[static_cast<std::size_t>(split_a)];
        const int c2 = term_to_lia_col[static_cast<std::size_t>(split_b)];
        const auto pk = detail_v17::ord_pair(split_a, split_b);

        int lt_child = -1, eq_child = -1, gt_child = -1;

        // Branch 1: split_a < split_b
        {
            bool added = active_diseqs.insert(pk).second;
            std::vector<double> r(static_cast<std::size_t>(num_lia_cols), 0.0);
            r[static_cast<std::size_t>(c1)] = 1.0;
            r[static_cast<std::size_t>(c2)] = -1.0;
            extra_lia_rows.push_back({std::move(r), -1.0});
            lt_child = self(self, depth + 1);
            extra_lia_rows.pop_back();
            if (added) active_diseqs.erase(pk);
            if (found_sat || aborted || lt_child < 0) return -1;
        }

        // Branch 2: split_a == split_b
        {
            bool added = active_assumed_eqs.insert(pk).second;
            std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
            r1[static_cast<std::size_t>(c1)] = 1.0;
            r1[static_cast<std::size_t>(c2)] = -1.0;
            std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
            r2[static_cast<std::size_t>(c1)] = -1.0;
            r2[static_cast<std::size_t>(c2)] = 1.0;
            extra_lia_rows.push_back({std::move(r1), 0.0});
            extra_lia_rows.push_back({std::move(r2), 0.0});
            eq_child = self(self, depth + 1);
            extra_lia_rows.pop_back();
            extra_lia_rows.pop_back();
            if (added) active_assumed_eqs.erase(pk);
            if (found_sat || aborted || eq_child < 0) return -1;
        }

        // Branch 3: split_a > split_b
        {
            bool added = active_diseqs.insert(pk).second;
            std::vector<double> r(static_cast<std::size_t>(num_lia_cols), 0.0);
            r[static_cast<std::size_t>(c1)] = -1.0;
            r[static_cast<std::size_t>(c2)] = 1.0;
            extra_lia_rows.push_back({std::move(r), -1.0});
            gt_child = self(self, depth + 1);
            extra_lia_rows.pop_back();
            if (added) active_diseqs.erase(pk);
            if (found_sat || aborted || gt_child < 0) return -1;
        }

        AufliaProofNode node;
        node.kind = AufliaNodeKind::SPLIT_TRICHOTOMY;
        node.split_t1 = split_a;
        node.split_t2 = split_b;
        node.lt_child = lt_child;
        node.eq_child = eq_child;
        node.gt_child = gt_child;
        int id = static_cast<int>(proof.nodes.size());
        proof.nodes.push_back(std::move(node));
        return id;
    };

    int root_idx = search(search, 0);
    auto t1 = std::chrono::steady_clock::now();
    out.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    if (found_sat) {
        out.status = AufliaStatus::SAT;
        out.sat_model = std::move(found_model);
        auto tv0 = std::chrono::steady_clock::now();
        AufliaSatVerifyResult chk = verify_auflia_sat_model(inst, out.sat_model);
        auto tv1 = std::chrono::steady_clock::now();
        out.verify_ms = std::chrono::duration<double, std::milli>(tv1 - tv0).count();
        out.certified = chk.ok;
        out.verify_reason = chk.reason;
        return out;
    }

    if (!aborted && root_idx >= 0) {
        proof.root = root_idx;
        out.status = AufliaStatus::UNSAT;
        out.unsat_proof = std::move(proof);
        auto tv0 = std::chrono::steady_clock::now();
        AufliaUnsatVerifyResult chk = verify_auflia_unsat_proof(inst, out.unsat_proof);
        auto tv1 = std::chrono::steady_clock::now();
        out.verify_ms = std::chrono::duration<double, std::milli>(tv1 - tv0).count();
        out.certified = chk.ok;
        out.proof_nodes = chk.nodes_visited;
        out.eq_steps_checked = chk.eq_steps_checked;
        out.mccarthy_steps_checked = chk.mccarthy_steps_checked;
        out.euf_leaves_checked = chk.euf_leaves_checked;
        out.lia_leaves_checked = chk.lia_leaves_checked;
        out.lia_farkas_leaves_checked = chk.lia_farkas_leaves_checked;
        out.verify_reason = chk.reason;
        return out;
    }

    out.status = AufliaStatus::UNKNOWN;
    out.verify_reason = "AUFLIA search aborted or exceeded node/depth budget";
    return out;
}

// ============================================================================
// Realistic QF_AUFLIA Benchmark Suite (7 benchmarks: 5 UNSAT + 2 SAT)
// ============================================================================
inline std::vector<AufliaBenchmark> build_auflia_benchmark_suite() {
    std::vector<AufliaBenchmark> suite;

    // 1. AUFLIA-Swap-Invariant-UNSAT:
    //    A1 = store(A0, i, select(A0, j)), A2 = store(A1, j, select(A0, i)),
    //    0 <= i, i + 1 <= j <= 10, assert select(A2, i) != select(A0, j) -> UNSAT
    {
        AufliaInstance inst;
        inst.num_int_vars = 2;
        // 0: A0, 1: i, 2: j, 3: select(A0, i), 4: select(A0, j),
        // 5: A1 = store(A0, i, select(A0, j)), 6: A2 = store(A1, j, select(A0, i)),
        // 7: select(A1, i), 8: select(A2, i)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "A0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "i", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "j", 1, 0, {}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 1}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 2}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 1, 4}},
            {AufliaTermKind::STORE, "", -1, 0, {5, 2, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {5, 1}},
            {AufliaTermKind::SELECT, "", -1, 0, {6, 1}}
        };
        inst.disequalities = {{8, 4}}; // select(A2, i) != select(A0, j)
        inst.lia_constraints = {
            {{1}, {-1}, 0},         // i >= 0
            {{1, 2}, {1, -1}, -1},  // i - j <= -1 (i < j)
            {{2}, {1}, 10}          // j <= 10
        };
        suite.push_back({"AUFLIA-Swap-Invariant-UNSAT", "Array Swap Invariant", std::move(inst), AufliaStatus::UNSAT});
    }

    // 2. AUFLIA-RingBuffer-Alias-UNSAT:
    //    0 <= w <= 7, w - r <= 0, r - w <= 0 (forces w == r),
    //    buf1 = store(buf0, w, val), val >= 100, select(buf1, r) <= 99 -> UNSAT
    {
        AufliaInstance inst;
        inst.num_int_vars = 3;
        // 0: buf0, 1: w, 2: r, 3: val, 4: buf1 = store(buf0, w, val), 5: select(buf1, r)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "buf0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "w", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "r", 1, 0, {}},
            {AufliaTermKind::INT_VAR, "val", 2, 0, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 1, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 2}}
        };
        inst.lia_constraints = {
            {{1}, {-1}, 0},        // w >= 0
            {{1}, {1}, 7},         // w <= 7
            {{1, 2}, {1, -1}, 0},  // w - r <= 0
            {{2, 1}, {1, -1}, 0},  // r - w <= 0
            {{3}, {-1}, -100},     // val >= 100
            {{5}, {1}, 99}         // select(buf1, r) <= 99
        };
        suite.push_back({"AUFLIA-RingBuffer-Alias-UNSAT", "Ring-Buffer Aliasing", std::move(inst), AufliaStatus::UNSAT});
    }

    // 3. AUFLIA-Store-Load-UF-Congruence-UNSAT:
    //    Combines all 3 theories: LIA forces k1 == k2 -> UF CONG h(k1) == h(k2)
    //    -> McCarthy ROW1 select(store(M0, h(k1), 42), h(k2)) == 42 -> contradicts != 42.
    {
        AufliaInstance inst;
        inst.num_int_vars = 2;
        // 0: M0, 1: k1, 2: k2, 3: 42, 4: h(k1), 5: h(k2),
        // 6: M1 = store(M0, h(k1), 42), 7: select(M1, h(k2))
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "M0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "k1", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "k2", 1, 0, {}},
            {AufliaTermKind::INT_CONST, "42", -1, 42, {}},
            {AufliaTermKind::UF_APP, "h", -1, 0, {1}},
            {AufliaTermKind::UF_APP, "h", -1, 0, {2}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 4, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {6, 5}}
        };
        inst.disequalities = {{7, 3}}; // select(M1, h(k2)) != 42
        inst.lia_constraints = {
            {{1, 2}, {1, -1}, 0}, // k1 <= k2
            {{2, 1}, {1, -1}, 0}, // k2 <= k1
            {{1}, {-1}, 0},       // k1 >= 0
            {{1}, {1}, 64}        // k1 <= 64
        };
        suite.push_back({"AUFLIA-Store-Load-UF-Congruence-UNSAT", "Memory + Hash Congruence", std::move(inst), AufliaStatus::UNSAT});
    }

    // 4. AUFLIA-Buffer-Bounds-NonInterference-UNSAT:
    //    p >= 0, q >= p + 4, M1 = store(M0, q, 999), select(M0, p) <= 10, select(M1, p) >= 11 -> UNSAT
    {
        AufliaInstance inst;
        inst.num_int_vars = 2;
        // 0: M0, 1: p, 2: q, 3: 999, 4: M1 = store(M0, q, 999),
        // 5: select(M0, p), 6: select(M1, p)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "M0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "p", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "q", 1, 0, {}},
            {AufliaTermKind::INT_CONST, "999", -1, 999, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 2, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 1}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 1}}
        };
        inst.lia_constraints = {
            {{1}, {-1}, 0},         // p >= 0
            {{1, 2}, {1, -1}, -4},  // p - q <= -4 (q >= p + 4)
            {{5}, {1}, 10},         // select(M0, p) <= 10
            {{6}, {-1}, -11}        // select(M1, p) >= 11
        };
        suite.push_back({"AUFLIA-Buffer-Bounds-NonInterference-UNSAT", "Buffer Bounds Non-Interference", std::move(inst), AufliaStatus::UNSAT});
    }

    // 5. AUFLIA-StateMachine-Parity-UNSAT:
    //    cur = 2*k (even), probe = 2*m + 1 (odd), 0 <= k, m <= 3.
    //    Requires real LIA B&B integer parity proof that cur != probe,
    //    then McCarthy ROW2 proves select(S1, probe) == select(S0, probe) == 0, contradicting >= 1!
    {
        AufliaInstance inst;
        inst.num_int_vars = 4; // k(0), m(1), cur(2), probe(3)
        // 0: S0, 1: k, 2: m, 3: cur, 4: probe, 5: 1,
        // 6: S1 = store(S0, cur, 1), 7: select(S0, probe), 8: select(S1, probe)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "S0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "k", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "m", 1, 0, {}},
            {AufliaTermKind::INT_VAR, "cur", 2, 0, {}},
            {AufliaTermKind::INT_VAR, "probe", 3, 0, {}},
            {AufliaTermKind::INT_CONST, "1", -1, 1, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 3, 5}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 4}},
            {AufliaTermKind::SELECT, "", -1, 0, {6, 4}}
        };
        inst.lia_constraints = {
            {{1}, {-1}, 0}, {{1}, {1}, 2},      // 0 <= k <= 2
            {{2}, {-1}, 0}, {{2}, {1}, 2},      // 0 <= m <= 2
            {{3, 1}, {1, -2}, 0},               // cur - 2*k <= 0
            {{3, 1}, {-1, 2}, 0},               // -cur + 2*k <= 0  (cur == 2k)
            {{4, 2}, {1, -2}, 1},               // probe - 2*m <= 1
            {{4, 2}, {-1, 2}, -1},              // -probe + 2*m <= -1 (probe == 2m + 1)
            {{7}, {1}, 0}, {{7}, {-1}, 0},      // select(S0, probe) == 0
            {{8}, {-1}, -1}                     // select(S1, probe) >= 1
        };
        suite.push_back({"AUFLIA-StateMachine-Parity-UNSAT", "Array State Machine Parity", std::move(inst), AufliaStatus::UNSAT});
    }

    // 6. AUFLIA-RingBuffer-Overwrite-SAT:
    //    0 <= i, j <= 5, M1 = store(M0, i, 77), select(M0, j) == 10, select(M1, j) == 77, h(i) == h(j) -> SAT
    {
        AufliaInstance inst;
        inst.num_int_vars = 2;
        // 0: M0, 1: i, 2: j, 3: 77, 4: M1 = store(M0, i, 77),
        // 5: select(M0, j), 6: select(M1, j), 7: h(i), 8: h(j)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "M0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "i", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "j", 1, 0, {}},
            {AufliaTermKind::INT_CONST, "77", -1, 77, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 1, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 2}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 2}},
            {AufliaTermKind::UF_APP, "h", -1, 0, {1}},
            {AufliaTermKind::UF_APP, "h", -1, 0, {2}}
        };
        inst.equalities = {{7, 8}};
        inst.lia_constraints = {
            {{1}, {-1}, 0}, {{1}, {1}, 5},
            {{2}, {-1}, 0}, {{2}, {1}, 5},
            {{5}, {1}, 10}, {{5}, {-1}, -10},
            {{6}, {1}, 77}, {{6}, {-1}, -77}
        };
        suite.push_back({"AUFLIA-RingBuffer-Overwrite-SAT", "Ring-Buffer Overwrite Model", std::move(inst), AufliaStatus::SAT});
    }

    // 7. AUFLIA-Memory-Alias-Bug-SAT:
    //    Missing disjointness guard: 0 <= p <= q <= 4, M1 = store(M0, q, 999),
    //    select(M0, p) == 5, select(M1, p) >= 500 -> SAT (finds aliasing counterexample p == q!)
    {
        AufliaInstance inst;
        inst.num_int_vars = 2;
        // 0: M0, 1: p, 2: q, 3: 999, 4: M1 = store(M0, q, 999),
        // 5: select(M0, p), 6: select(M1, p)
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "M0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "p", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "q", 1, 0, {}},
            {AufliaTermKind::INT_CONST, "999", -1, 999, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 2, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 1}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 1}}
        };
        inst.lia_constraints = {
            {{1}, {-1}, 0}, {{1}, {1}, 4},
            {{2}, {-1}, 0}, {{2}, {1}, 4},
            {{1, 2}, {1, -1}, 0},             // p <= q (missing strict p < q guard!)
            {{5}, {1}, 5}, {{5}, {-1}, -5},   // select(M0, p) == 5
            {{6}, {-1}, -500}                 // select(M1, p) >= 500
        };
        suite.push_back({"AUFLIA-Memory-Alias-Bug-SAT", "Memory Aliasing Counterexample", std::move(inst), AufliaStatus::SAT});
    }

    return suite;
}

} // namespace northstar::auflia

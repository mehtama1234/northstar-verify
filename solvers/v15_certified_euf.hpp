#pragma once

#include "../oracle/euf_lia_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace northstar::euf {

using northstar::oracle::EufEq;
using northstar::oracle::EufInstance;
using northstar::oracle::EufProofRule;
using northstar::oracle::EufProofStep;
using northstar::oracle::EufTerm;
using northstar::oracle::EufUnsatProof;
using northstar::oracle::EufVerifyResult;
using northstar::oracle::verify_euf_sat_model;
using northstar::oracle::verify_euf_unsat_proof;

enum class EufStatus {
    SAT,
    UNSAT,
    UNKNOWN
};

inline const char* euf_status_str(EufStatus s) {
    switch (s) {
        case EufStatus::SAT: return "SAT";
        case EufStatus::UNSAT: return "UNSAT";
        case EufStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct EufSolveResult {
    std::string name;
    std::string domain;
    EufStatus status = EufStatus::UNKNOWN;
    bool certified = false;
    int num_terms = 0;
    int num_equalities = 0;
    int num_disequalities = 0;
    std::size_t proof_steps = 0;
    std::size_t num_classes = 0;
    EufUnsatProof unsat_proof;
    std::vector<int> sat_partition;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::string verify_reason;
};

struct EufBenchmark {
    std::string name;
    std::string domain;
    EufInstance inst;
    EufStatus expected_status = EufStatus::UNSAT;
};

namespace detail_euf {

struct PfEdge {
    bool is_axiom = false;
    int axiom_index = -1;
    int orig_a = -1;
    int orig_b = -1;
};

struct PendingMerge {
    int a = -1;
    int b = -1;
    PfEdge edge;
};

using SigKey = std::pair<std::string, std::vector<int>>;

} // namespace detail_euf

// Certified QF_EUF Congruence Closure Prover with Proof-Forest Explanation Extraction.
inline EufSolveResult solve_and_certify_euf(const std::string& name,
                                            const std::string& domain,
                                            const EufInstance& inst) {
    auto t0 = std::chrono::steady_clock::now();
    EufSolveResult out;
    out.name = name;
    out.domain = domain;
    out.num_terms = static_cast<int>(inst.terms.size());
    out.num_equalities = static_cast<int>(inst.equalities.size());
    out.num_disequalities = static_cast<int>(inst.disequalities.size());

    const int n = out.num_terms;
    if (n <= 0) {
        out.status = EufStatus::UNKNOWN;
        out.verify_reason = "Empty EUF term table";
        return out;
    }

    // Validate term IDs before solving.
    for (int i = 0; i < n; ++i) {
        if (inst.terms[static_cast<std::size_t>(i)].symbol.empty()) {
            out.status = EufStatus::UNKNOWN;
            out.verify_reason = "Empty term symbol";
            return out;
        }
        for (int a : inst.terms[static_cast<std::size_t>(i)].args) {
            if (a < 0 || a >= n) {
                out.status = EufStatus::UNKNOWN;
                out.verify_reason = "Term arg out of range";
                return out;
            }
        }
    }
    for (const auto& eq : inst.equalities) {
        if (eq.lhs < 0 || eq.lhs >= n || eq.rhs < 0 || eq.rhs >= n) {
            out.status = EufStatus::UNKNOWN;
            out.verify_reason = "Equality term ID out of range";
            return out;
        }
    }
    for (const auto& deq : inst.disequalities) {
        if (deq.lhs < 0 || deq.lhs >= n || deq.rhs < 0 || deq.rhs >= n) {
            out.status = EufStatus::UNKNOWN;
            out.verify_reason = "Disequality term ID out of range";
            return out;
        }
    }

    // Equivalence class structures (eager representative array + member lists + use lists).
    std::vector<int> rep(static_cast<std::size_t>(n));
    std::vector<std::vector<int>> members(static_cast<std::size_t>(n));
    std::vector<std::vector<int>> use_list(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        rep[static_cast<std::size_t>(i)] = i;
        members[static_cast<std::size_t>(i)].push_back(i);
    }
    for (int i = 0; i < n; ++i) {
        for (int a : inst.terms[static_cast<std::size_t>(i)].args) {
            use_list[static_cast<std::size_t>(a)].push_back(i);
        }
    }

    // Proof forest (uncompressed forest of axiom & congruence merge edges).
    std::vector<int> pf_parent(static_cast<std::size_t>(n), -1);
    std::vector<detail_euf::PfEdge> pf_edge(static_cast<std::size_t>(n));

    auto reroot_pf = [&](int u) {
        std::vector<int> path;
        int cur = u;
        while (cur != -1) {
            path.push_back(cur);
            cur = pf_parent[static_cast<std::size_t>(cur)];
        }
        for (std::size_t i = path.size(); i-- > 1; ) {
            int child = path[i - 1];
            int parent = path[i];
            pf_parent[static_cast<std::size_t>(parent)] = child;
            pf_edge[static_cast<std::size_t>(parent)] = pf_edge[static_cast<std::size_t>(child)];
        }
        pf_parent[static_cast<std::size_t>(u)] = -1;
        pf_edge[static_cast<std::size_t>(u)] = detail_euf::PfEdge{};
    };

    auto make_sig = [&](int tid) -> detail_euf::SigKey {
        const auto& t = inst.terms[static_cast<std::size_t>(tid)];
        std::vector<int> mapped;
        mapped.reserve(t.args.size());
        for (int a : t.args) {
            mapped.push_back(rep[static_cast<std::size_t>(a)]);
        }
        return {t.symbol, std::move(mapped)};
    };

    std::map<detail_euf::SigKey, int> sig_table;
    std::deque<detail_euf::PendingMerge> worklist;

    // 1. Register initial signatures for all terms (catches identical 0-ary constants or duplicates).
    for (int i = 0; i < n; ++i) {
        auto sig = make_sig(i);
        auto it = sig_table.find(sig);
        if (it == sig_table.end()) {
            sig_table.emplace(std::move(sig), i);
        } else if (it->second != i) {
            detail_euf::PfEdge e;
            e.is_axiom = false;
            e.orig_a = i;
            e.orig_b = it->second;
            worklist.push_back({i, it->second, e});
        }
    }

    // 2. Enqueue all asserted equalities as AXIOM merges.
    for (int i = 0; i < static_cast<int>(inst.equalities.size()); ++i) {
        const auto& eq = inst.equalities[static_cast<std::size_t>(i)];
        detail_euf::PfEdge e;
        e.is_axiom = true;
        e.axiom_index = i;
        e.orig_a = eq.lhs;
        e.orig_b = eq.rhs;
        worklist.push_back({eq.lhs, eq.rhs, e});
    }

    // 3. Congruence-closure fixpoint loop.
    while (!worklist.empty()) {
        detail_euf::PendingMerge pm = worklist.front();
        worklist.pop_front();

        int ra = rep[static_cast<std::size_t>(pm.a)];
        int rb = rep[static_cast<std::size_t>(pm.b)];
        if (ra == rb) continue;

        // Union-by-size for equivalence classes; keep ra as smaller class.
        if (members[static_cast<std::size_t>(ra)].size() >
            members[static_cast<std::size_t>(rb)].size()) {
            std::swap(ra, rb);
        }

        // Update proof forest: re-root pm.a's tree at pm.a and attach to pm.b.
        reroot_pf(pm.a);
        pf_parent[static_cast<std::size_t>(pm.a)] = pm.b;
        pf_edge[static_cast<std::size_t>(pm.a)] = pm.edge;

        // Move members of ra into rb.
        for (int u : members[static_cast<std::size_t>(ra)]) {
            rep[static_cast<std::size_t>(u)] = rb;
            members[static_cast<std::size_t>(rb)].push_back(u);
        }
        members[static_cast<std::size_t>(ra)].clear();

        // Re-hash terms in use_list[ra] and detect new congruences.
        for (int u : use_list[static_cast<std::size_t>(ra)]) {
            auto sig = make_sig(u);
            auto it = sig_table.find(sig);
            if (it == sig_table.end()) {
                sig_table.emplace(std::move(sig), u);
            } else {
                int v = it->second;
                if (rep[static_cast<std::size_t>(u)] != rep[static_cast<std::size_t>(v)]) {
                    detail_euf::PfEdge ce;
                    ce.is_axiom = false;
                    ce.orig_a = u;
                    ce.orig_b = v;
                    worklist.push_back({u, v, ce});
                }
            }
            use_list[static_cast<std::size_t>(rb)].push_back(u);
        }
        use_list[static_cast<std::size_t>(ra)].clear();
    }

    // 4. Check all asserted disequalities.
    int contradicted_idx = -1;
    for (int i = 0; i < static_cast<int>(inst.disequalities.size()); ++i) {
        const auto& deq = inst.disequalities[static_cast<std::size_t>(i)];
        if (rep[static_cast<std::size_t>(deq.lhs)] == rep[static_cast<std::size_t>(deq.rhs)]) {
            contradicted_idx = i;
            break;
        }
    }

    if (contradicted_idx != -1) {
        // UNSAT: extract formal proof steps from proof forest.
        out.status = EufStatus::UNSAT;
        EufUnsatProof proof;
        proof.disequality_index = contradicted_idx;
        std::map<std::pair<int, int>, int> memo;

        auto emit_step = [&](EufProofStep st) -> int {
            auto key = std::make_pair(st.lhs, st.rhs);
            auto it = memo.find(key);
            if (it != memo.end()) return it->second;
            int idx = static_cast<int>(proof.steps.size());
            proof.steps.push_back(std::move(st));
            memo.emplace(key, idx);
            return idx;
        };

        auto explain = [&](auto&& self, int u, int v) -> int {
            auto it = memo.find({u, v});
            if (it != memo.end()) return it->second;
            if (u == v) {
                EufProofStep st;
                st.rule = EufProofRule::REFL;
                st.lhs = u;
                st.rhs = u;
                return emit_step(std::move(st));
            }

            // Collect ancestor chains to root in proof forest.
            std::vector<int> anc_u;
            for (int cur = u; cur != -1; cur = pf_parent[static_cast<std::size_t>(cur)]) {
                anc_u.push_back(cur);
            }
            std::vector<int> anc_v;
            for (int cur = v; cur != -1; cur = pf_parent[static_cast<std::size_t>(cur)]) {
                anc_v.push_back(cur);
            }

            // Find lowest common ancestor from the root ends.
            std::size_t iu = anc_u.size();
            std::size_t iv = anc_v.size();
            while (iu > 0 && iv > 0 && anc_u[iu - 1] == anc_v[iv - 1]) {
                --iu;
                --iv;
            }
            // Path: anc_u[0..iu] (up edges from child to parent) followed by
            //       anc_v[iv..0] (down edges from parent to child).
            struct PathEdge {
                int from;
                int to;
                detail_euf::PfEdge edge;
            };
            std::vector<PathEdge> path_edges;
            for (std::size_t k = 0; k < iu; ++k) {
                int child = anc_u[k];
                int parent = anc_u[k + 1];
                path_edges.push_back({child, parent, pf_edge[static_cast<std::size_t>(child)]});
            }
            for (std::size_t k = iv; k-- > 0; ) {
                int parent = anc_v[k + 1];
                int child = anc_v[k];
                path_edges.push_back({parent, child, pf_edge[static_cast<std::size_t>(child)]});
            }

            auto emit_edge = [&](const PathEdge& pe) -> int {
                auto mit = memo.find({pe.from, pe.to});
                if (mit != memo.end()) return mit->second;
                if (pe.edge.is_axiom) {
                    EufProofStep ax;
                    ax.rule = EufProofRule::AXIOM;
                    ax.lhs = pe.edge.orig_a;
                    ax.rhs = pe.edge.orig_b;
                    ax.axiom_index = pe.edge.axiom_index;
                    int ax_id = emit_step(std::move(ax));
                    if (pe.from == pe.edge.orig_a && pe.to == pe.edge.orig_b) {
                        return ax_id;
                    }
                    EufProofStep sym;
                    sym.rule = EufProofRule::SYMM;
                    sym.lhs = pe.from;
                    sym.rhs = pe.to;
                    sym.premises = {ax_id};
                    return emit_step(std::move(sym));
                } else {
                    const auto& tL = inst.terms[static_cast<std::size_t>(pe.from)];
                    const auto& tR = inst.terms[static_cast<std::size_t>(pe.to)];
                    std::vector<int> arg_premises;
                    arg_premises.reserve(tL.args.size());
                    for (std::size_t k = 0; k < tL.args.size(); ++k) {
                        arg_premises.push_back(self(self, tL.args[k], tR.args[k]));
                    }
                    EufProofStep cg;
                    cg.rule = EufProofRule::CONG;
                    cg.lhs = pe.from;
                    cg.rhs = pe.to;
                    cg.premises = std::move(arg_premises);
                    return emit_step(std::move(cg));
                }
            };

            std::vector<int> edge_steps;
            edge_steps.reserve(path_edges.size());
            for (const auto& pe : path_edges) {
                edge_steps.push_back(emit_edge(pe));
            }

            int cur_step = edge_steps[0];
            for (std::size_t k = 1; k < edge_steps.size(); ++k) {
                EufProofStep tr;
                tr.rule = EufProofRule::TRANS;
                tr.lhs = u;
                tr.rhs = path_edges[k].to;
                tr.premises = {cur_step, edge_steps[k]};
                cur_step = emit_step(std::move(tr));
            }
            return cur_step;
        };

        const auto& target = inst.disequalities[static_cast<std::size_t>(contradicted_idx)];
        int final_step = explain(explain, target.lhs, target.rhs);
        // Ensure final step is literally at proof.steps.back() (in case memo hit an earlier step).
        if (final_step != static_cast<int>(proof.steps.size()) - 1) {
            // Re-emit via REFL + TRANS so final step is at the back.
            EufProofStep rf;
            rf.rule = EufProofRule::REFL;
            rf.lhs = target.rhs;
            rf.rhs = target.rhs;
            int rf_id = static_cast<int>(proof.steps.size());
            proof.steps.push_back(std::move(rf));
            EufProofStep tr;
            tr.rule = EufProofRule::TRANS;
            tr.lhs = target.lhs;
            tr.rhs = target.rhs;
            tr.premises = {final_step, rf_id};
            proof.steps.push_back(std::move(tr));
        }

        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();

        auto v0 = std::chrono::steady_clock::now();
        EufVerifyResult vres = verify_euf_unsat_proof(inst, proof);
        out.verify_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - v0).count();
        out.certified = vres.ok;
        out.proof_steps = proof.steps.size();
        out.verify_reason = vres.reason;
        out.unsat_proof = std::move(proof);
        return out;
    }

    // SAT: no disequality contradicted; rep[] is a valid congruence-closed partition.
    out.status = EufStatus::SAT;
    out.sat_partition = rep;
    out.solve_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    auto v0 = std::chrono::steady_clock::now();
    EufVerifyResult vres = verify_euf_sat_model(inst, out.sat_partition);
    out.verify_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - v0).count();
    out.certified = vres.ok;
    out.num_classes = vres.num_classes;
    out.verify_reason = vres.reason;
    return out;
}

// ============================================================================
// 6 Certified QF_EUF Benchmarks (4 UNSAT + 2 SAT)
// ============================================================================
inline std::vector<EufBenchmark> build_euf_benchmark_suite() {
    std::vector<EufBenchmark> suite;

    // 1. Hardware 5-Stage Pipeline Register-Bypass Forwarding Equivalence (UNSAT)
    {
        EufInstance inst;
        // 0: alu_out, 1: reg_wb, 2: fwd_a, 3: op_b,
        // 4: alu(fwd_a, op_b), 5: alu(alu_out, op_b),
        // 6: mem_addr(alu(fwd_a, op_b)), 7: mem_addr(alu(alu_out, op_b))
        inst.terms = {
            {"alu_out", {}},
            {"reg_wb", {}},
            {"fwd_a", {}},
            {"op_b", {}},
            {"alu", {2, 3}},
            {"alu", {0, 3}},
            {"mem_addr", {4}},
            {"mem_addr", {5}}
        };
        inst.equalities = {
            {1, 0}, // reg_wb == alu_out
            {2, 1}  // fwd_a == reg_wb
        };
        inst.disequalities = {
            {6, 7}  // mem_addr(alu(fwd_a, op_b)) != mem_addr(alu(alu_out, op_b))
        };
        suite.push_back({"EUF-Pipeline-Register-Bypass-UNSAT", "Hardware Pipeline", std::move(inst), EufStatus::UNSAT});
    }

    // 2. Compiler GVN / Common Subexpression Elimination (UNSAT)
    {
        EufInstance inst;
        // 0: x0, 1: x1, 2: c, 3: offset, 4: mem,
        // 5: mul(x0, c), 6: mul(x1, c), 7: y0, 8: y1,
        // 9: add(y0, offset), 10: add(y1, offset), 11: z0, 12: z1,
        // 13: load(mem, z0), 14: load(mem, z1)
        inst.terms = {
            {"x0", {}},
            {"x1", {}},
            {"c", {}},
            {"offset", {}},
            {"mem", {}},
            {"mul", {0, 2}},
            {"mul", {1, 2}},
            {"y0", {}},
            {"y1", {}},
            {"add", {7, 3}},
            {"add", {8, 3}},
            {"z0", {}},
            {"z1", {}},
            {"load", {4, 11}},
            {"load", {4, 12}}
        };
        inst.equalities = {
            {1, 0},   // x1 == x0
            {7, 5},   // y0 == mul(x0, c)
            {8, 6},   // y1 == mul(x1, c)
            {11, 9},  // z0 == add(y0, offset)
            {12, 10}  // z1 == add(y1, offset)
        };
        inst.disequalities = {
            {13, 14}  // load(mem, z0) != load(mem, z1)
        };
        suite.push_back({"EUF-Compiler-CSE-GVN-UNSAT", "Compiler Optimization", std::move(inst), EufStatus::UNSAT});
    }

    // 3. Nested Congruence Closure: f^3(a) == a /\ f^5(a) == a |- f(a) == a (UNSAT)
    {
        EufInstance inst;
        // 0: a, 1: f(a), 2: f^2(a), 3: f^3(a), 4: f^4(a), 5: f^5(a)
        inst.terms = {
            {"a", {}},
            {"f", {0}},
            {"f", {1}},
            {"f", {2}},
            {"f", {3}},
            {"f", {4}}
        };
        inst.equalities = {
            {3, 0}, // f^3(a) == a
            {5, 0}  // f^5(a) == a
        };
        inst.disequalities = {
            {1, 0}  // f(a) != a
        };
        suite.push_back({"EUF-Diamond-Congruence-Chain-UNSAT", "Congruence Closure", std::move(inst), EufStatus::UNSAT});
    }

    // 4. Cache Coherence Tag-Alias Equivalence (UNSAT)
    {
        EufInstance inst;
        // 0: base1, 1: base2, 2: idx1, 3: idx2, 4: cache,
        // 5: add(base1, idx1), 6: add(base2, idx2), 7: addr1, 8: addr2,
        // 9: tag(addr1), 10: tag(addr2), 11: read(cache, tag(addr1)), 12: read(cache, tag(addr2))
        inst.terms = {
            {"base1", {}},
            {"base2", {}},
            {"idx1", {}},
            {"idx2", {}},
            {"cache", {}},
            {"add", {0, 2}},
            {"add", {1, 3}},
            {"addr1", {}},
            {"addr2", {}},
            {"tag", {7}},
            {"tag", {8}},
            {"read", {4, 9}},
            {"read", {4, 10}}
        };
        inst.equalities = {
            {0, 1}, // base1 == base2
            {2, 3}, // idx1 == idx2
            {7, 5}, // addr1 == add(base1, idx1)
            {8, 6}  // addr2 == add(base2, idx2)
        };
        inst.disequalities = {
            {11, 12} // read(cache, tag(addr1)) != read(cache, tag(addr2))
        };
        suite.push_back({"EUF-Cache-Coherence-Tag-Alias-UNSAT", "Memory Coherence", std::move(inst), EufStatus::UNSAT});
    }

    // 5. Distinct Branch Paths with Divergent Inputs (SAT)
    {
        EufInstance inst;
        // 0: a, 1: b, 2: x, 3: y, 4: f(a, x), 5: f(b, y), 6: g(f(a, x)), 7: g(f(b, y))
        inst.terms = {
            {"a", {}},
            {"b", {}},
            {"x", {}},
            {"y", {}},
            {"f", {0, 2}},
            {"f", {1, 3}},
            {"g", {4}},
            {"g", {5}}
        };
        inst.equalities = {
            {0, 1}  // a == b
        };
        inst.disequalities = {
            {2, 3}, // x != y
            {6, 7}  // g(f(a, x)) != g(f(b, y))
        };
        suite.push_back({"EUF-Distinct-Branch-Paths-SAT", "Control Flow", std::move(inst), EufStatus::SAT});
    }

    // 6. Non-Commutative Uninterpreted ALU Operation (SAT)
    {
        EufInstance inst;
        // 0: a, 1: b, 2: sub(a, b), 3: sub(b, a), 4: norm(sub(a, b)), 5: norm(sub(b, a))
        inst.terms = {
            {"a", {}},
            {"b", {}},
            {"sub", {0, 1}},
            {"sub", {1, 0}},
            {"norm", {2}},
            {"norm", {3}}
        };
        inst.equalities = {};
        inst.disequalities = {
            {0, 1}, // a != b
            {2, 3}, // sub(a, b) != sub(b, a)
            {4, 5}  // norm(sub(a, b)) != norm(sub(b, a))
        };
        suite.push_back({"EUF-Non-Commutative-ALU-SAT", "ALU Equivalence", std::move(inst), EufStatus::SAT});
    }

    return suite;
}

} // namespace northstar::euf

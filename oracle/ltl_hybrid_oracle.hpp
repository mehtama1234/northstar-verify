#pragma once

#include <algorithm>
#include <array>
#include <cfenv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stack>
#include <string>
#include <utility>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// Frozen v10.0.0 Oracle — Directed-Rounding FP64 Primitives
// ============================================================================

struct RoundingGuardV10 {
    int prev_mode = FE_TONEAREST;
    explicit RoundingGuardV10(int mode) {
        prev_mode = std::fegetround();
        std::fesetround(mode);
    }
    ~RoundingGuardV10() { std::fesetround(prev_mode); }
    RoundingGuardV10(const RoundingGuardV10&) = delete;
    RoundingGuardV10& operator=(const RoundingGuardV10&) = delete;
};

inline double v10_add_down(double a, double b) {
    RoundingGuardV10 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double v10_add_up(double a, double b) {
    RoundingGuardV10 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double v10_sub_down(double a, double b) {
    RoundingGuardV10 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double v10_sub_up(double a, double b) {
    RoundingGuardV10 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double v10_mul_down(double a, double b) {
    RoundingGuardV10 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double v10_mul_up(double a, double b) {
    RoundingGuardV10 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double v10_div_down(double a, double b) {
    RoundingGuardV10 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double v10_div_up(double a, double b) {
    RoundingGuardV10 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

struct IntervalV10 {
    double lo = 0.0;
    double hi = 0.0;
};

inline bool iv10_valid(IntervalV10 a) {
    return std::isfinite(a.lo) && std::isfinite(a.hi) && a.lo <= a.hi;
}

inline IntervalV10 iv10_add(IntervalV10 a, IntervalV10 b) {
    return {v10_add_down(a.lo, b.lo), v10_add_up(a.hi, b.hi)};
}

inline IntervalV10 iv10_sub(IntervalV10 a, IntervalV10 b) {
    return {v10_sub_down(a.lo, b.hi), v10_sub_up(a.hi, b.lo)};
}

inline IntervalV10 iv10_mul(IntervalV10 a, IntervalV10 b) {
    double p1d = v10_mul_down(a.lo, b.lo);
    double p2d = v10_mul_down(a.lo, b.hi);
    double p3d = v10_mul_down(a.hi, b.lo);
    double p4d = v10_mul_down(a.hi, b.hi);
    double p1u = v10_mul_up(a.lo, b.lo);
    double p2u = v10_mul_up(a.lo, b.hi);
    double p3u = v10_mul_up(a.hi, b.lo);
    double p4u = v10_mul_up(a.hi, b.hi);
    return {
        std::min({p1d, p2d, p3d, p4d}),
        std::max({p1u, p2u, p3u, p4u}),
    };
}

inline IntervalV10 iv10_scale(double s, IntervalV10 a) {
    return iv10_mul({s, s}, a);
}

inline IntervalV10 iv10_hull(IntervalV10 a, IntervalV10 b) {
    return {std::min(a.lo, b.lo), std::max(a.hi, b.hi)};
}

// ============================================================================
// Part A (v23): Certified LTL Buchi Model-Checking Oracle
// ============================================================================

struct KripkeModel {
    int num_states = 0;
    int num_aps = 0;
    std::vector<std::string> ap_names;
    std::vector<std::string> state_names;
    std::vector<int> initial_states;
    std::vector<uint32_t> labels; // labels[s] = bitmask of APs true in state s
    std::vector<std::vector<int>> transitions;
};

struct BuchiEdge {
    int to = 0;
    uint32_t guard_mask = 0;
    uint32_t guard_val = 0;
};

struct BuchiAutomaton {
    int num_states = 0;
    std::vector<int> initial_states;
    std::vector<bool> accepting;
    std::vector<std::vector<BuchiEdge>> transitions;
};

struct ProductState {
    int k_state = 0;
    int b_state = 0;
    bool operator==(const ProductState& o) const {
        return k_state == o.k_state && b_state == o.b_state;
    }
    bool operator<(const ProductState& o) const {
        if (k_state != o.k_state) return k_state < o.k_state;
        return b_state < o.b_state;
    }
};

enum class LtlVerdict {
    SATISFIED,
    VIOLATED
};

inline const char* ltl_verdict_str(LtlVerdict v) {
    return (v == LtlVerdict::SATISFIED) ? "SATISFIED" : "VIOLATED";
}

struct LtlCertificate {
    LtlVerdict verdict = LtlVerdict::SATISFIED;
    // For SATISFIED: complete reachable product state set (Empty-Buchi proof).
    std::vector<ProductState> reachable_states;
    // For VIOLATED: lasso counterexample (prefix followed by cycle).
    std::vector<ProductState> prefix;
    std::vector<ProductState> cycle;
};

struct LtlOracleReport {
    bool ok = false;
    std::string reason;
    uint64_t reachable_states_checked = 0;
    uint64_t transitions_checked = 0;
    uint64_t scc_count = 0;
    uint64_t lasso_prefix_len = 0;
    uint64_t lasso_cycle_len = 0;
};

namespace detail_v10 {

inline bool validate_kripke_and_buchi(const KripkeModel& kripke,
                                      const BuchiAutomaton& buchi,
                                      std::string& err) {
    if (kripke.num_states <= 0) {
        err = "Kripke model has non-positive state count";
        return false;
    }
    if (static_cast<int>(kripke.labels.size()) != kripke.num_states ||
        static_cast<int>(kripke.transitions.size()) != kripke.num_states) {
        err = "Kripke labels/transitions size mismatch";
        return false;
    }
    if (kripke.initial_states.empty()) {
        err = "Kripke model has no initial states";
        return false;
    }
    for (int s0 : kripke.initial_states) {
        if (s0 < 0 || s0 >= kripke.num_states) {
            err = "Kripke initial state out of range";
            return false;
        }
    }
    for (int s = 0; s < kripke.num_states; ++s) {
        for (int t : kripke.transitions[static_cast<std::size_t>(s)]) {
            if (t < 0 || t >= kripke.num_states) {
                err = "Kripke transition target out of range";
                return false;
            }
        }
    }
    if (buchi.num_states <= 0) {
        err = "Buchi automaton has non-positive state count";
        return false;
    }
    if (static_cast<int>(buchi.accepting.size()) != buchi.num_states ||
        static_cast<int>(buchi.transitions.size()) != buchi.num_states) {
        err = "Buchi accepting/transitions size mismatch";
        return false;
    }
    if (buchi.initial_states.empty()) {
        err = "Buchi automaton has no initial states";
        return false;
    }
    for (int q0 : buchi.initial_states) {
        if (q0 < 0 || q0 >= buchi.num_states) {
            err = "Buchi initial state out of range";
            return false;
        }
    }
    for (int q = 0; q < buchi.num_states; ++q) {
        for (const auto& e : buchi.transitions[static_cast<std::size_t>(q)]) {
            if (e.to < 0 || e.to >= buchi.num_states) {
                err = "Buchi transition target out of range";
                return false;
            }
        }
    }
    return true;
}

inline bool is_valid_product_init(const KripkeModel& kripke,
                                  const BuchiAutomaton& buchi,
                                  ProductState ps) {
    bool k_ok = std::find(kripke.initial_states.begin(), kripke.initial_states.end(), ps.k_state) !=
                kripke.initial_states.end();
    bool b_ok = std::find(buchi.initial_states.begin(), buchi.initial_states.end(), ps.b_state) !=
                buchi.initial_states.end();
    return k_ok && b_ok;
}

inline bool is_valid_product_step(const KripkeModel& kripke,
                                  const BuchiAutomaton& buchi,
                                  ProductState u,
                                  ProductState v) {
    if (u.k_state < 0 || u.k_state >= kripke.num_states ||
        v.k_state < 0 || v.k_state >= kripke.num_states ||
        u.b_state < 0 || u.b_state >= buchi.num_states ||
        v.b_state < 0 || v.b_state >= buchi.num_states) {
        return false;
    }
    const auto& kt = kripke.transitions[static_cast<std::size_t>(u.k_state)];
    if (std::find(kt.begin(), kt.end(), v.k_state) == kt.end()) {
        return false;
    }
    uint32_t lbl = kripke.labels[static_cast<std::size_t>(u.k_state)];
    const auto& bt = buchi.transitions[static_cast<std::size_t>(u.b_state)];
    for (const auto& e : bt) {
        if (e.to == v.b_state && ((lbl & e.guard_mask) == e.guard_val)) {
            return true;
        }
    }
    return false;
}

} // namespace detail_v10

inline LtlOracleReport verify_ltl_certificate(const KripkeModel& kripke,
                                              const BuchiAutomaton& buchi,
                                              const LtlCertificate& cert) {
    LtlOracleReport rep;
    std::string err;
    if (!detail_v10::validate_kripke_and_buchi(kripke, buchi, err)) {
        rep.reason = err;
        return rep;
    }

    if (cert.verdict == LtlVerdict::SATISFIED) {
        if (cert.reachable_states.empty()) {
            rep.reason = "SATISFIED certificate has empty reachable_states";
            return rep;
        }
        std::map<ProductState, int> idx_of;
        for (std::size_t i = 0; i < cert.reachable_states.size(); ++i) {
            ProductState ps = cert.reachable_states[i];
            if (ps.k_state < 0 || ps.k_state >= kripke.num_states ||
                ps.b_state < 0 || ps.b_state >= buchi.num_states) {
                rep.reason = "Reachable product state out of range";
                return rep;
            }
            if (idx_of.count(ps)) {
                rep.reason = "Duplicate state in reachable_states";
                return rep;
            }
            idx_of[ps] = static_cast<int>(i);
        }

        // 1. Verify all initial product states are included.
        for (int s0 : kripke.initial_states) {
            for (int q0 : buchi.initial_states) {
                ProductState init_ps{s0, q0};
                if (!idx_of.count(init_ps)) {
                    rep.reason = "Initial product state missing from certified reachable set";
                    return rep;
                }
            }
        }

        // 2. Verify full transition closure & construct product adjacency list.
        const int n = static_cast<int>(cert.reachable_states.size());
        std::vector<std::vector<int>> adj(static_cast<std::size_t>(n));
        uint64_t trans_checked = 0;
        for (int u = 0; u < n; ++u) {
            ProductState ps = cert.reachable_states[static_cast<std::size_t>(u)];
            uint32_t lbl = kripke.labels[static_cast<std::size_t>(ps.k_state)];
            const auto& k_succs = kripke.transitions[static_cast<std::size_t>(ps.k_state)];
            const auto& b_edges = buchi.transitions[static_cast<std::size_t>(ps.b_state)];
            for (const auto& be : b_edges) {
                if ((lbl & be.guard_mask) != be.guard_val) continue;
                for (int ks : k_succs) {
                    ProductState nxt{ks, be.to};
                    auto it = idx_of.find(nxt);
                    if (it == idx_of.end()) {
                        rep.reason = "Reachable product set is not closed under Kripke x Buchi transitions";
                        return rep;
                    }
                    adj[static_cast<std::size_t>(u)].push_back(it->second);
                    ++trans_checked;
                }
            }
        }

        // 3. Independent Tarjan SCC check: confirm ZERO non-trivial accepting SCCs.
        std::vector<int> index(static_cast<std::size_t>(n), -1);
        std::vector<int> lowlink(static_cast<std::size_t>(n), 0);
        std::vector<bool> on_stack(static_cast<std::size_t>(n), false);
        std::vector<int> st;
        int cur_index = 0;
        uint64_t scc_count = 0;
        bool found_accepting_cycle = false;

        // Iterative Tarjan to avoid deep recursion stack issues.
        struct Frame {
            int u;
            std::size_t next_edge;
        };
        for (int start = 0; start < n && !found_accepting_cycle; ++start) {
            if (index[static_cast<std::size_t>(start)] != -1) continue;
            std::vector<Frame> call_stack;
            index[static_cast<std::size_t>(start)] = lowlink[static_cast<std::size_t>(start)] = cur_index++;
            st.push_back(start);
            on_stack[static_cast<std::size_t>(start)] = true;
            call_stack.push_back({start, 0});

            while (!call_stack.empty() && !found_accepting_cycle) {
                auto& fr = call_stack.back();
                int u = fr.u;
                const auto& nbrs = adj[static_cast<std::size_t>(u)];
                if (fr.next_edge < nbrs.size()) {
                    int w = nbrs[fr.next_edge++];
                    if (index[static_cast<std::size_t>(w)] == -1) {
                        index[static_cast<std::size_t>(w)] = lowlink[static_cast<std::size_t>(w)] = cur_index++;
                        st.push_back(w);
                        on_stack[static_cast<std::size_t>(w)] = true;
                        call_stack.push_back({w, 0});
                    } else if (on_stack[static_cast<std::size_t>(w)]) {
                        lowlink[static_cast<std::size_t>(u)] =
                            std::min(lowlink[static_cast<std::size_t>(u)], index[static_cast<std::size_t>(w)]);
                    }
                } else {
                    if (lowlink[static_cast<std::size_t>(u)] == index[static_cast<std::size_t>(u)]) {
                        ++scc_count;
                        std::vector<int> comp;
                        while (true) {
                            int w = st.back();
                            st.pop_back();
                            on_stack[static_cast<std::size_t>(w)] = false;
                            comp.push_back(w);
                            if (w == u) break;
                        }
                        bool non_trivial = (comp.size() > 1);
                        if (!non_trivial && comp.size() == 1) {
                            int single = comp[0];
                            for (int nb : adj[static_cast<std::size_t>(single)]) {
                                if (nb == single) {
                                    non_trivial = true;
                                    break;
                                }
                            }
                        }
                        if (non_trivial) {
                            for (int node : comp) {
                                ProductState ps = cert.reachable_states[static_cast<std::size_t>(node)];
                                if (buchi.accepting[static_cast<std::size_t>(ps.b_state)]) {
                                    found_accepting_cycle = true;
                                    break;
                                }
                            }
                        }
                    }
                    int finished = u;
                    call_stack.pop_back();
                    if (!call_stack.empty()) {
                        int parent = call_stack.back().u;
                        lowlink[static_cast<std::size_t>(parent)] =
                            std::min(lowlink[static_cast<std::size_t>(parent)],
                                     lowlink[static_cast<std::size_t>(finished)]);
                    }
                }
            }
        }

        if (found_accepting_cycle) {
            rep.reason = "Independent Tarjan SCC found a reachable accepting cycle (SATISFIED refuted)";
            return rep;
        }

        rep.ok = true;
        rep.reason = "EMPTY BUCHI CERTIFIED (CLOSED + TARJAN SCC OK)";
        rep.reachable_states_checked = static_cast<uint64_t>(n);
        rep.transitions_checked = trans_checked;
        rep.scc_count = scc_count;
        return rep;
    }

    // VIOLATED: Independently replay lasso (prefix, cycle).
    if (cert.cycle.empty()) {
        rep.reason = "VIOLATED lasso certificate has empty cycle";
        return rep;
    }
    ProductState first_state = cert.prefix.empty() ? cert.cycle.front() : cert.prefix.front();
    if (!detail_v10::is_valid_product_init(kripke, buchi, first_state)) {
        rep.reason = "Lasso does not begin at a valid initial Kripke x Buchi state";
        return rep;
    }

    uint64_t steps_checked = 0;
    for (std::size_t i = 0; i + 1 < cert.prefix.size(); ++i) {
        if (!detail_v10::is_valid_product_step(kripke, buchi, cert.prefix[i], cert.prefix[i + 1])) {
            rep.reason = "Illegal transition in lasso prefix";
            return rep;
        }
        ++steps_checked;
    }
    if (!cert.prefix.empty()) {
        if (!detail_v10::is_valid_product_step(kripke, buchi, cert.prefix.back(), cert.cycle.front())) {
            rep.reason = "Illegal transition from lasso prefix to cycle entry";
            return rep;
        }
        ++steps_checked;
    }
    for (std::size_t i = 0; i + 1 < cert.cycle.size(); ++i) {
        if (!detail_v10::is_valid_product_step(kripke, buchi, cert.cycle[i], cert.cycle[i + 1])) {
            rep.reason = "Illegal transition inside lasso cycle";
            return rep;
        }
        ++steps_checked;
    }
    if (!detail_v10::is_valid_product_step(kripke, buchi, cert.cycle.back(), cert.cycle.front())) {
        rep.reason = "Lasso cycle does not legally close (cycle.back() -> cycle.front())";
        return rep;
    }
    ++steps_checked;

    bool has_accepting = false;
    for (const auto& ps : cert.cycle) {
        if (buchi.accepting[static_cast<std::size_t>(ps.b_state)]) {
            has_accepting = true;
            break;
        }
    }
    if (!has_accepting) {
        rep.reason = "Lasso cycle contains zero accepting Buchi states";
        return rep;
    }

    rep.ok = true;
    rep.reason = "LASSO COUNTEREXAMPLE CERTIFIED";
    rep.transitions_checked = steps_checked;
    rep.lasso_prefix_len = static_cast<uint64_t>(cert.prefix.size());
    rep.lasso_cycle_len = static_cast<uint64_t>(cert.cycle.size());
    return rep;
}

// ============================================================================
// Part B (v24): Certified Hybrid-Automaton Outward-Rounded Flowpipe Oracle
// ============================================================================

struct HybridBox {
    std::vector<double> lo;
    std::vector<double> hi;
};

struct HybridMode {
    std::string name;
    std::vector<double> A; // dim * dim row-major: x' = A x + b
    std::vector<double> b; // dim
    HybridBox inv_box;     // mode invariant box
};

struct HybridEdge {
    std::string name;
    int from_mode = 0;
    int to_mode = 0;
    HybridBox guard_box;
    std::vector<double> reset_A; // dim * dim
    std::vector<double> reset_b; // dim
};

struct HybridBadRegion {
    int mode = -1; // -1 means any mode
    HybridBox box;
};

struct HybridAutomaton {
    int dim = 2;
    int num_modes = 0;
    double horizon_T = 10.0;
    int init_mode = 0;
    HybridBox init_box;
    std::vector<HybridMode> modes;
    std::vector<HybridEdge> edges;
    std::vector<HybridBadRegion> bad_regions;
};

enum class HybridStatus {
    SAFE,
    UNSAFE
};

inline const char* hybrid_status_str(HybridStatus s) {
    return (s == HybridStatus::SAFE) ? "SAFE" : "UNSAFE";
}

struct FlowpipeSegment {
    int mode = 0;
    double t_start = 0.0;
    double t_end = 0.0;
    HybridBox x_start;
    HybridBox enclosure; // Picard-Lindelof enclosure over [t_start, t_end]
    HybridBox x_end;     // 2nd-order Taylor-model enclosure at t_end
};

enum class ConcreteStepKind {
    FLOW,
    JUMP
};

struct HybridConcreteStep {
    ConcreteStepKind kind = ConcreteStepKind::FLOW;
    double dt = 0.0;      // for FLOW
    int edge_idx = -1;    // for JUMP
};

struct HybridCertificate {
    HybridStatus status = HybridStatus::SAFE;
    // For SAFE:
    // Axis-aligned partition grid coordinates along each dimension (size dim; each grid[d] has >=2 sorted points)
    // OR empty to signify a single initial box covering ha.init_box.
    std::vector<std::vector<double>> init_grid;
    std::vector<FlowpipeSegment> segments;
    // For UNSAFE:
    int init_mode = 0;
    std::vector<double> x0;
    std::vector<HybridConcreteStep> steps;
};

struct HybridOracleReport {
    bool ok = false;
    std::string reason;
    uint64_t segments_checked = 0;
    uint64_t mode_switches_checked = 0;
    uint64_t rk4_trajectories_checked = 0;
    uint64_t rk4_unsound_count = 0;
    double bad_time = 0.0;
    std::vector<double> bad_state;
};

namespace detail_v10 {

inline bool box_valid(const HybridBox& b, int dim) {
    if (static_cast<int>(b.lo.size()) != dim || static_cast<int>(b.hi.size()) != dim) return false;
    for (int i = 0; i < dim; ++i) {
        if (!std::isfinite(b.lo[static_cast<std::size_t>(i)]) ||
            !std::isfinite(b.hi[static_cast<std::size_t>(i)]) ||
            b.lo[static_cast<std::size_t>(i)] > b.hi[static_cast<std::size_t>(i)]) {
            return false;
        }
    }
    return true;
}

inline bool box_contains_box(const HybridBox& outer, const HybridBox& inner, int dim, double tol = 0.0) {
    for (int i = 0; i < dim; ++i) {
        if (inner.lo[static_cast<std::size_t>(i)] < outer.lo[static_cast<std::size_t>(i)] - tol) return false;
        if (inner.hi[static_cast<std::size_t>(i)] > outer.hi[static_cast<std::size_t>(i)] + tol) return false;
    }
    return true;
}

inline bool box_contains_point(const HybridBox& b, const std::vector<double>& x, int dim, double tol = 0.0) {
    if (static_cast<int>(x.size()) != dim) return false;
    for (int i = 0; i < dim; ++i) {
        if (!std::isfinite(x[static_cast<std::size_t>(i)])) return false;
        if (x[static_cast<std::size_t>(i)] < b.lo[static_cast<std::size_t>(i)] - tol ||
            x[static_cast<std::size_t>(i)] > b.hi[static_cast<std::size_t>(i)] + tol) {
            return false;
        }
    }
    return true;
}

inline bool box_intersects(const HybridBox& a, const HybridBox& b, int dim, HybridBox* out = nullptr) {
    HybridBox inter;
    if (out) {
        inter.lo.resize(static_cast<std::size_t>(dim));
        inter.hi.resize(static_cast<std::size_t>(dim));
    }
    for (int i = 0; i < dim; ++i) {
        double lo = std::max(a.lo[static_cast<std::size_t>(i)], b.lo[static_cast<std::size_t>(i)]);
        double hi = std::min(a.hi[static_cast<std::size_t>(i)], b.hi[static_cast<std::size_t>(i)]);
        if (lo > hi) return false;
        if (out) {
            inter.lo[static_cast<std::size_t>(i)] = lo;
            inter.hi[static_cast<std::size_t>(i)] = hi;
        }
    }
    if (out) *out = std::move(inter);
    return true;
}

inline bool box_strictly_disjoint(const HybridBox& a, const HybridBox& b, int dim) {
    for (int i = 0; i < dim; ++i) {
        if (a.hi[static_cast<std::size_t>(i)] < b.lo[static_cast<std::size_t>(i)] ||
            a.lo[static_cast<std::size_t>(i)] > b.hi[static_cast<std::size_t>(i)]) {
            return true;
        }
    }
    return false;
}

inline HybridBox iv_mat_vec_add(const std::vector<IntervalV10>& M,
                                const HybridBox& x,
                                const std::vector<IntervalV10>& c,
                                int dim) {
    HybridBox out;
    out.lo.resize(static_cast<std::size_t>(dim));
    out.hi.resize(static_cast<std::size_t>(dim));
    for (int i = 0; i < dim; ++i) {
        IntervalV10 acc = c[static_cast<std::size_t>(i)];
        for (int j = 0; j < dim; ++j) {
            IntervalV10 xj{x.lo[static_cast<std::size_t>(j)], x.hi[static_cast<std::size_t>(j)]};
            acc = iv10_add(acc, iv10_mul(M[static_cast<std::size_t>(i * dim + j)], xj));
        }
        out.lo[static_cast<std::size_t>(i)] = acc.lo;
        out.hi[static_cast<std::size_t>(i)] = acc.hi;
    }
    return out;
}

inline HybridBox iv_affine_map(const std::vector<double>& A,
                               const HybridBox& x,
                               const std::vector<double>& b,
                               int dim) {
    std::vector<IntervalV10> ivA(static_cast<std::size_t>(dim * dim));
    std::vector<IntervalV10> ivb(static_cast<std::size_t>(dim));
    for (int i = 0; i < dim * dim; ++i) ivA[static_cast<std::size_t>(i)] = {A[static_cast<std::size_t>(i)], A[static_cast<std::size_t>(i)]};
    for (int i = 0; i < dim; ++i) ivb[static_cast<std::size_t>(i)] = {b[static_cast<std::size_t>(i)], b[static_cast<std::size_t>(i)]};
    return iv_mat_vec_add(ivA, x, ivb, dim);
}

inline std::vector<double> ode_rhs(const HybridMode& mode, const std::vector<double>& x, int dim) {
    std::vector<double> dx(static_cast<std::size_t>(dim), 0.0);
    for (int i = 0; i < dim; ++i) {
        double s = mode.b[static_cast<std::size_t>(i)];
        for (int j = 0; j < dim; ++j) {
            s += mode.A[static_cast<std::size_t>(i * dim + j)] * x[static_cast<std::size_t>(j)];
        }
        dx[static_cast<std::size_t>(i)] = s;
    }
    return dx;
}

inline std::vector<double> rk4_step(const HybridMode& mode, const std::vector<double>& x, double h, int dim) {
    auto k1 = ode_rhs(mode, x, dim);
    std::vector<double> tmp(static_cast<std::size_t>(dim));
    for (int i = 0; i < dim; ++i) tmp[static_cast<std::size_t>(i)] = x[static_cast<std::size_t>(i)] + 0.5 * h * k1[static_cast<std::size_t>(i)];
    auto k2 = ode_rhs(mode, tmp, dim);
    for (int i = 0; i < dim; ++i) tmp[static_cast<std::size_t>(i)] = x[static_cast<std::size_t>(i)] + 0.5 * h * k2[static_cast<std::size_t>(i)];
    auto k3 = ode_rhs(mode, tmp, dim);
    for (int i = 0; i < dim; ++i) tmp[static_cast<std::size_t>(i)] = x[static_cast<std::size_t>(i)] + h * k3[static_cast<std::size_t>(i)];
    auto k4 = ode_rhs(mode, tmp, dim);
    std::vector<double> nxt(static_cast<std::size_t>(dim));
    for (int i = 0; i < dim; ++i) {
        nxt[static_cast<std::size_t>(i)] =
            x[static_cast<std::size_t>(i)] +
            (h / 6.0) * (k1[static_cast<std::size_t>(i)] + 2.0 * k2[static_cast<std::size_t>(i)] +
                         2.0 * k3[static_cast<std::size_t>(i)] + k4[static_cast<std::size_t>(i)]);
    }
    return nxt;
}

inline double halton_v10(uint64_t idx, uint64_t base) {
    double f = 1.0;
    double r = 0.0;
    uint64_t i = idx;
    while (i > 0) {
        f /= static_cast<double>(base);
        r += f * static_cast<double>(i % base);
        i /= base;
    }
    return r;
}

inline bool validate_hybrid_automaton(const HybridAutomaton& ha, std::string& err) {
    if (ha.dim <= 0 || ha.dim > 8) {
        err = "Hybrid automaton dim out of supported range [1..8]";
        return false;
    }
    if (ha.num_modes <= 0 || static_cast<int>(ha.modes.size()) != ha.num_modes) {
        err = "Hybrid automaton num_modes mismatch";
        return false;
    }
    if (!std::isfinite(ha.horizon_T) || ha.horizon_T <= 0.0) {
        err = "Hybrid automaton horizon_T must be positive finite";
        return false;
    }
    if (ha.init_mode < 0 || ha.init_mode >= ha.num_modes) {
        err = "Hybrid automaton init_mode out of range";
        return false;
    }
    if (!box_valid(ha.init_box, ha.dim)) {
        err = "Hybrid automaton init_box invalid";
        return false;
    }
    for (const auto& m : ha.modes) {
        if (static_cast<int>(m.A.size()) != ha.dim * ha.dim ||
            static_cast<int>(m.b.size()) != ha.dim ||
            !box_valid(m.inv_box, ha.dim)) {
            err = "Hybrid mode A/b/inv_box invalid";
            return false;
        }
        for (double v : m.A) if (!std::isfinite(v)) { err = "Non-finite A entry"; return false; }
        for (double v : m.b) if (!std::isfinite(v)) { err = "Non-finite b entry"; return false; }
    }
    for (const auto& e : ha.edges) {
        if (e.from_mode < 0 || e.from_mode >= ha.num_modes ||
            e.to_mode < 0 || e.to_mode >= ha.num_modes ||
            static_cast<int>(e.reset_A.size()) != ha.dim * ha.dim ||
            static_cast<int>(e.reset_b.size()) != ha.dim ||
            !box_valid(e.guard_box, ha.dim)) {
            err = "Hybrid edge invalid";
            return false;
        }
        for (double v : e.reset_A) if (!std::isfinite(v)) { err = "Non-finite reset_A"; return false; }
        for (double v : e.reset_b) if (!std::isfinite(v)) { err = "Non-finite reset_b"; return false; }
    }
    for (const auto& br : ha.bad_regions) {
        if (!box_valid(br.box, ha.dim)) {
            err = "Hybrid bad region box invalid";
            return false;
        }
    }
    return true;
}

inline bool is_in_bad(const HybridAutomaton& ha, int mode, const std::vector<double>& x, double tol = 0.0) {
    for (const auto& br : ha.bad_regions) {
        if (br.mode != -1 && br.mode != mode) continue;
        if (box_contains_point(br.box, x, ha.dim, tol)) return true;
    }
    return false;
}

} // namespace detail_v10

inline HybridOracleReport verify_hybrid_certificate(const HybridAutomaton& ha,
                                                    const HybridCertificate& cert) {
    HybridOracleReport rep;
    std::string err;
    if (!detail_v10::validate_hybrid_automaton(ha, err)) {
        rep.reason = err;
        return rep;
    }

    const int d = ha.dim;

    if (cert.status == HybridStatus::SAFE) {
        if (cert.segments.empty()) {
            rep.reason = "SAFE hybrid certificate has zero flowpipe segments";
            return rep;
        }

        // Index segments by mode for fast closure lookups.
        std::vector<std::vector<std::size_t>> segs_by_mode(static_cast<std::size_t>(ha.num_modes));
        for (std::size_t i = 0; i < cert.segments.size(); ++i) {
            const auto& seg = cert.segments[i];
            if (seg.mode < 0 || seg.mode >= ha.num_modes) {
                rep.reason = "Flowpipe segment mode out of range";
                return rep;
            }
            if (!std::isfinite(seg.t_start) || !std::isfinite(seg.t_end) ||
                seg.t_start < -1e-12 || seg.t_end <= seg.t_start) {
                rep.reason = "Flowpipe segment invalid time interval";
                return rep;
            }
            if (!detail_v10::box_valid(seg.x_start, d) ||
                !detail_v10::box_valid(seg.enclosure, d) ||
                !detail_v10::box_valid(seg.x_end, d)) {
                rep.reason = "Flowpipe segment contains invalid/NaN box";
                return rep;
            }
            segs_by_mode[static_cast<std::size_t>(seg.mode)].push_back(i);
        }

        // 1. Verify initial box coverage (single box or axis-aligned grid partition).
        std::vector<HybridBox> required_init_cells;
        if (cert.init_grid.empty()) {
            required_init_cells.push_back(ha.init_box);
        } else {
            if (static_cast<int>(cert.init_grid.size()) != d) {
                rep.reason = "init_grid dimension mismatch";
                return rep;
            }
            for (int axis = 0; axis < d; ++axis) {
                const auto& pts = cert.init_grid[static_cast<std::size_t>(axis)];
                if (pts.size() < 2) {
                    rep.reason = "init_grid axis has fewer than 2 points";
                    return rep;
                }
                for (double p : pts) {
                    if (!std::isfinite(p)) {
                        rep.reason = "Non-finite point in init_grid";
                        return rep;
                    }
                }
                if (pts.front() > ha.init_box.lo[static_cast<std::size_t>(axis)] ||
                    pts.back() < ha.init_box.hi[static_cast<std::size_t>(axis)]) {
                    rep.reason = "init_grid does not span ha.init_box";
                    return rep;
                }
                for (std::size_t k = 0; k + 1 < pts.size(); ++k) {
                    if (pts[k + 1] <= pts[k]) {
                        rep.reason = "init_grid coordinates not strictly increasing";
                        return rep;
                    }
                }
            }
            // Enumerate all grid cells.
            std::vector<std::size_t> counts(static_cast<std::size_t>(d));
            std::size_t total_cells = 1;
            for (int axis = 0; axis < d; ++axis) {
                counts[static_cast<std::size_t>(axis)] = cert.init_grid[static_cast<std::size_t>(axis)].size() - 1;
                total_cells *= counts[static_cast<std::size_t>(axis)];
            }
            required_init_cells.reserve(total_cells);
            for (std::size_t flat = 0; flat < total_cells; ++flat) {
                HybridBox cell;
                cell.lo.resize(static_cast<std::size_t>(d));
                cell.hi.resize(static_cast<std::size_t>(d));
                std::size_t rem = flat;
                for (int axis = 0; axis < d; ++axis) {
                    std::size_t idx = rem % counts[static_cast<std::size_t>(axis)];
                    rem /= counts[static_cast<std::size_t>(axis)];
                    cell.lo[static_cast<std::size_t>(axis)] = cert.init_grid[static_cast<std::size_t>(axis)][idx];
                    cell.hi[static_cast<std::size_t>(axis)] = cert.init_grid[static_cast<std::size_t>(axis)][idx + 1];
                }
                required_init_cells.push_back(std::move(cell));
            }
        }

        for (const auto& cell : required_init_cells) {
            bool covered = false;
            for (std::size_t idx : segs_by_mode[static_cast<std::size_t>(ha.init_mode)]) {
                const auto& seg = cert.segments[idx];
                if (seg.t_start <= 1e-12 &&
                    detail_v10::box_contains_box(seg.x_start, cell, d, 0.0)) {
                    covered = true;
                    break;
                }
            }
            if (!covered) {
                rep.reason = "Initial box / partition cell not covered by t=0 flowpipe segment";
                return rep;
            }
        }

        // 2. Verify every segment's outward-rounded Picard-Lindelof enclosure, 2nd-order Taylor-model
        //    endpoint enclosure, zero overlap with BAD regions, and continuation/mode-switch closure.
        uint64_t switches_checked = 0;

        for (std::size_t si = 0; si < cert.segments.size(); ++si) {
            const auto& seg = cert.segments[si];
            const auto& mode = ha.modes[static_cast<std::size_t>(seg.mode)];
            double dt_lo = v10_sub_down(seg.t_end, seg.t_start);
            double dt_hi = v10_sub_up(seg.t_end, seg.t_start);
            if (dt_lo <= 0.0) {
                rep.reason = "Non-positive outward-rounded dt";
                return rep;
            }
            IntervalV10 iv_dt{dt_lo, dt_hi};
            IntervalV10 iv_0_dt{0.0, dt_hi};

            // (a) Outward-rounded Picard-Lindelof check:
            //     x_start + [0, dt] * (A * enclosure + b) <= enclosure
            HybridBox f_B = detail_v10::iv_affine_map(mode.A, seg.enclosure, mode.b, d);
            for (int i = 0; i < d; ++i) {
                IntervalV10 fi{f_B.lo[static_cast<std::size_t>(i)], f_B.hi[static_cast<std::size_t>(i)]};
                IntervalV10 xs{seg.x_start.lo[static_cast<std::size_t>(i)], seg.x_start.hi[static_cast<std::size_t>(i)]};
                IntervalV10 picard = iv10_add(xs, iv10_mul(iv_0_dt, fi));
                if (picard.lo < seg.enclosure.lo[static_cast<std::size_t>(i)] ||
                    picard.hi > seg.enclosure.hi[static_cast<std::size_t>(i)]) {
                    rep.reason = "Outward-rounded Picard-Lindelof enclosure violated (unsoundly tight flowpipe)";
                    return rep;
                }
            }

            // (b) Outward-rounded 2nd-order Taylor-model endpoint enclosure:
            //     M(dt) = I + dt*A + (dt^2/2)*A^2
            //     c(dt) = (dt*I + (dt^2/2)*A) * b
            //     R3 = (dt^3/6) * A^2 * (A * enclosure + b)
            //     M(dt)*x_start + c(dt) + R3 <= x_end
            IntervalV10 iv_dt2_half = iv10_mul(iv10_mul(iv_dt, iv_dt), {0.5, 0.5});
            IntervalV10 iv_dt3_sixth = iv10_mul(iv10_mul(iv10_mul(iv_dt, iv_dt), iv_dt),
                                                {v10_div_down(1.0, 6.0), v10_div_up(1.0, 6.0)});

            std::vector<IntervalV10> ivA(static_cast<std::size_t>(d * d));
            std::vector<IntervalV10> ivA2(static_cast<std::size_t>(d * d), {0.0, 0.0});
            std::vector<IntervalV10> ivM(static_cast<std::size_t>(d * d), {0.0, 0.0});
            std::vector<IntervalV10> ivC(static_cast<std::size_t>(d), {0.0, 0.0});

            for (int i = 0; i < d * d; ++i) {
                double aij = mode.A[static_cast<std::size_t>(i)];
                ivA[static_cast<std::size_t>(i)] = {aij, aij};
            }
            for (int i = 0; i < d; ++i) {
                for (int j = 0; j < d; ++j) {
                    IntervalV10 sum{0.0, 0.0};
                    for (int k = 0; k < d; ++k) {
                        sum = iv10_add(sum, iv10_mul(ivA[static_cast<std::size_t>(i * d + k)],
                                                     ivA[static_cast<std::size_t>(k * d + j)]));
                    }
                    ivA2[static_cast<std::size_t>(i * d + j)] = sum;
                    IntervalV10 mij = iv10_add(iv10_mul(iv_dt, ivA[static_cast<std::size_t>(i * d + j)]),
                                               iv10_mul(iv_dt2_half, sum));
                    if (i == j) mij = iv10_add(mij, {1.0, 1.0});
                    ivM[static_cast<std::size_t>(i * d + j)] = mij;
                }
            }
            for (int i = 0; i < d; ++i) {
                IntervalV10 ci = iv10_mul(iv_dt, {mode.b[static_cast<std::size_t>(i)], mode.b[static_cast<std::size_t>(i)]});
                for (int j = 0; j < d; ++j) {
                    IntervalV10 bj{mode.b[static_cast<std::size_t>(j)], mode.b[static_cast<std::size_t>(j)]};
                    ci = iv10_add(ci, iv10_mul(iv10_mul(iv_dt2_half, ivA[static_cast<std::size_t>(i * d + j)]), bj));
                }
                ivC[static_cast<std::size_t>(i)] = ci;
            }

            // Remainder R3 = (dt^3/6) * A^2 * f_B
            std::vector<IntervalV10> zero_c(static_cast<std::size_t>(d), {0.0, 0.0});
            HybridBox A2_fB = detail_v10::iv_mat_vec_add(ivA2, f_B, zero_c, d);
            HybridBox taylor_main = detail_v10::iv_mat_vec_add(ivM, seg.x_start, ivC, d);
            for (int i = 0; i < d; ++i) {
                IntervalV10 rem = iv10_mul(iv_dt3_sixth, {A2_fB.lo[static_cast<std::size_t>(i)], A2_fB.hi[static_cast<std::size_t>(i)]});
                IntervalV10 end_iv = iv10_add({taylor_main.lo[static_cast<std::size_t>(i)], taylor_main.hi[static_cast<std::size_t>(i)]}, rem);
                if (end_iv.lo < seg.x_end.lo[static_cast<std::size_t>(i)] ||
                    end_iv.hi > seg.x_end.hi[static_cast<std::size_t>(i)]) {
                    rep.reason = "Outward-rounded 2nd-order Taylor-model endpoint violated (unsoundly tight x_end)";
                    return rep;
                }
            }

            // (c) Zero overlap with BAD regions.
            for (const auto& br : ha.bad_regions) {
                if (br.mode != -1 && br.mode != seg.mode) continue;
                if (!detail_v10::box_strictly_disjoint(seg.enclosure, br.box, d)) {
                    rep.reason = "Flowpipe enclosure overlaps BAD region";
                    return rep;
                }
            }

            // (d) Mode-switch closure: for every outgoing edge whose guard intersects enclosure,
            //     the outward-rounded reset image must be covered by a segment in to_mode starting <= seg.t_start.
            if (seg.t_start < ha.horizon_T - 1e-12) {
                for (const auto& edge : ha.edges) {
                    if (edge.from_mode != seg.mode) continue;
                    HybridBox g_inter;
                    if (!detail_v10::box_intersects(seg.enclosure, edge.guard_box, d, &g_inter)) continue;
                    HybridBox reset_img = detail_v10::iv_affine_map(edge.reset_A, g_inter, edge.reset_b, d);
                    bool covered = false;
                    for (std::size_t tidx : segs_by_mode[static_cast<std::size_t>(edge.to_mode)]) {
                        const auto& tseg = cert.segments[tidx];
                        // Because the ODE is autonomous, any segment starting at t_start' <= seg.t_start
                        // that continues through horizon_T covers trajectories jumping at any t in [seg.t_start, seg.t_end].
                        if (tseg.t_start <= seg.t_start + 1e-12 &&
                            detail_v10::box_contains_box(tseg.x_start, reset_img, d, 0.0)) {
                            covered = true;
                            break;
                        }
                    }
                    if (!covered) {
                        rep.reason = "Mode-switch guard intersection reset image not covered in target mode";
                        return rep;
                    }
                    ++switches_checked;
                }
            }

            // (e) Continuous continuation closure: if seg.t_end < horizon_T and x_end intersects inv_box,
            //     there must be a continuing segment in seg.mode at t_start == seg.t_end.
            if (seg.t_end < ha.horizon_T - 1e-12) {
                HybridBox cont_box;
                if (detail_v10::box_intersects(seg.x_end, mode.inv_box, d, &cont_box)) {
                    bool covered = false;
                    for (std::size_t cidx : segs_by_mode[static_cast<std::size_t>(seg.mode)]) {
                        const auto& cseg = cert.segments[cidx];
                        if (std::abs(cseg.t_start - seg.t_end) <= 1e-12 &&
                            detail_v10::box_contains_box(cseg.x_start, cont_box, d, 0.0)) {
                            covered = true;
                            break;
                        }
                    }
                    if (!covered) {
                        rep.reason = "Flowpipe continuous continuation missing before horizon_T";
                        return rep;
                    }
                }
            }
        }

        // 3. Independent dense RK4 concrete trajectory cross-check (>= 1,024 trajectories from corners + Halton).
        static constexpr uint64_t kPrimes[8] = {2, 3, 5, 7, 11, 13, 17, 19};
        const uint64_t num_corners = (d <= 6) ? (1ULL << d) : 64ULL;
        const uint64_t total_traj = 1024ULL;
        const int rk4_steps = 200;
        const double h_rk4 = ha.horizon_T / static_cast<double>(rk4_steps);
        uint64_t unsound = 0;

        for (uint64_t ti = 0; ti < total_traj; ++ti) {
            std::vector<double> x(static_cast<std::size_t>(d));
            if (ti < num_corners) {
                for (int axis = 0; axis < d; ++axis) {
                    bool hi_bit = ((ti >> axis) & 1ULL) != 0ULL;
                    x[static_cast<std::size_t>(axis)] =
                        hi_bit ? ha.init_box.hi[static_cast<std::size_t>(axis)]
                               : ha.init_box.lo[static_cast<std::size_t>(axis)];
                }
            } else {
                uint64_t h_idx = ti - num_corners + 1ULL;
                for (int axis = 0; axis < d; ++axis) {
                    double u = detail_v10::halton_v10(h_idx, kPrimes[axis]);
                    x[static_cast<std::size_t>(axis)] =
                        ha.init_box.lo[static_cast<std::size_t>(axis)] +
                        u * (ha.init_box.hi[static_cast<std::size_t>(axis)] - ha.init_box.lo[static_cast<std::size_t>(axis)]);
                }
            }

            int cur_mode = ha.init_mode;
            int jumps = 0;
            for (int step = 0; step <= rk4_steps; ++step) {
                // Check BAD region
                if (detail_v10::is_in_bad(ha, cur_mode, x, 0.0)) {
                    ++unsound;
                    break;
                }
                // Check containment inside union of certified enclosures for cur_mode
                bool inside_flowpipe = false;
                for (std::size_t idx : segs_by_mode[static_cast<std::size_t>(cur_mode)]) {
                    if (detail_v10::box_contains_point(cert.segments[idx].enclosure, x, d, 1e-7)) {
                        inside_flowpipe = true;
                        break;
                    }
                }
                if (!inside_flowpipe) {
                    ++unsound;
                    break;
                }
                if (step == rk4_steps) break;

                // Fire enabled mode switch if guard holds (prevent Zeno via jump cap per step).
                for (const auto& edge : ha.edges) {
                    if (edge.from_mode == cur_mode &&
                        detail_v10::box_contains_point(edge.guard_box, x, d, 0.0) &&
                        jumps < 32) {
                        std::vector<double> nx(static_cast<std::size_t>(d), 0.0);
                        for (int i = 0; i < d; ++i) {
                            double s = edge.reset_b[static_cast<std::size_t>(i)];
                            for (int j = 0; j < d; ++j) {
                                s += edge.reset_A[static_cast<std::size_t>(i * d + j)] * x[static_cast<std::size_t>(j)];
                            }
                            nx[static_cast<std::size_t>(i)] = s;
                        }
                        x = std::move(nx);
                        cur_mode = edge.to_mode;
                        ++jumps;
                        break;
                    }
                }

                x = detail_v10::rk4_step(ha.modes[static_cast<std::size_t>(cur_mode)], x, h_rk4, d);
            }
        }

        if (unsound > 0) {
            rep.rk4_trajectories_checked = total_traj;
            rep.rk4_unsound_count = unsound;
            rep.reason = "Dense RK4 cross-check detected trajectory escaping flowpipe or hitting BAD";
            return rep;
        }

        rep.ok = true;
        rep.reason = "HYBRID FLOWPIPE CERTIFIED (PICARD+TAYLOR+SWITCH+1024-RK4 OK)";
        rep.segments_checked = static_cast<uint64_t>(cert.segments.size());
        rep.mode_switches_checked = switches_checked;
        rep.rk4_trajectories_checked = total_traj;
        rep.rk4_unsound_count = 0;
        return rep;
    }

    // UNSAFE: Independently integrate concrete hybrid counterexample trajectory.
    if (cert.init_mode != ha.init_mode) {
        rep.reason = "Counterexample init_mode does not match automaton init_mode";
        return rep;
    }
    if (!detail_v10::box_contains_point(ha.init_box, cert.x0, d, 0.0)) {
        rep.reason = "Counterexample x0 outside ha.init_box";
        return rep;
    }
    if (cert.steps.empty()) {
        rep.reason = "Counterexample has zero steps";
        return rep;
    }

    int cur_mode = cert.init_mode;
    std::vector<double> x = cert.x0;
    double elapsed = 0.0;
    uint64_t switches_checked = 0;

    for (const auto& st : cert.steps) {
        if (st.kind == ConcreteStepKind::FLOW) {
            if (!std::isfinite(st.dt) || st.dt <= 0.0) {
                rep.reason = "Counterexample FLOW step has non-positive/NaN dt";
                return rep;
            }
            if (elapsed + st.dt > ha.horizon_T + 1e-9) {
                rep.reason = "Counterexample exceeds horizon_T";
                return rep;
            }
            int sub_steps = std::max(20, static_cast<int>(std::ceil(st.dt / 0.005)));
            double h = st.dt / static_cast<double>(sub_steps);
            const auto& mode = ha.modes[static_cast<std::size_t>(cur_mode)];
            for (int k = 0; k < sub_steps; ++k) {
                if (!detail_v10::box_contains_point(mode.inv_box, x, d, 1e-4)) {
                    rep.reason = "Counterexample violated mode invariant during FLOW";
                    return rep;
                }
                x = detail_v10::rk4_step(mode, x, h, d);
            }
            elapsed += st.dt;
        } else {
            if (st.edge_idx < 0 || st.edge_idx >= static_cast<int>(ha.edges.size())) {
                rep.reason = "Counterexample JUMP edge_idx out of range";
                return rep;
            }
            const auto& edge = ha.edges[static_cast<std::size_t>(st.edge_idx)];
            if (edge.from_mode != cur_mode) {
                rep.reason = "Counterexample JUMP from_mode mismatch";
                return rep;
            }
            if (!detail_v10::box_contains_point(edge.guard_box, x, d, 1e-4)) {
                rep.reason = "Counterexample JUMP guard not satisfied";
                return rep;
            }
            std::vector<double> nx(static_cast<std::size_t>(d), 0.0);
            for (int i = 0; i < d; ++i) {
                double s = edge.reset_b[static_cast<std::size_t>(i)];
                for (int j = 0; j < d; ++j) {
                    s += edge.reset_A[static_cast<std::size_t>(i * d + j)] * x[static_cast<std::size_t>(j)];
                }
                nx[static_cast<std::size_t>(i)] = s;
            }
            x = std::move(nx);
            cur_mode = edge.to_mode;
            ++switches_checked;
        }
    }

    if (!detail_v10::is_in_bad(ha, cur_mode, x, 0.0)) {
        rep.reason = "Counterexample trajectory does not enter any BAD region";
        return rep;
    }

    rep.ok = true;
    rep.reason = "HYBRID COUNTEREXAMPLE CERTIFIED (RK4 REPLAY ENTERED BAD)";
    rep.mode_switches_checked = switches_checked;
    rep.rk4_trajectories_checked = 1;
    rep.bad_time = elapsed;
    rep.bad_state = std::move(x);
    return rep;
}

} // namespace northstar::oracle

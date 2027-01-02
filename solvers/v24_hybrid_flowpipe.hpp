#pragma once

#include "../oracle/ltl_hybrid_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace northstar::hybrid_verify {

struct HybridBenchmark {
    std::string name;
    std::string domain;
    double step_dt = 0.05;
    northstar::oracle::HybridAutomaton ha;
    northstar::oracle::HybridStatus expected_status = northstar::oracle::HybridStatus::SAFE;
};

struct HybridVerifyResult {
    std::string name;
    std::string domain;
    northstar::oracle::HybridStatus status = northstar::oracle::HybridStatus::SAFE;
    bool certified = false;
    std::string oracle_reason;
    double solve_ms = 0.0;
    uint64_t num_modes = 0;
    uint64_t segments_checked = 0;
    uint64_t mode_switches_checked = 0;
    uint64_t rk4_trajectories_checked = 0;
    uint64_t rk4_unsound_count = 0;
    double bad_time = 0.0;
    northstar::oracle::HybridCertificate certificate;
};

struct HybridOmpRefinementResult {
    uint64_t total_boxes = 0;
    uint64_t certified_boxes = 0;
    uint64_t total_segments = 0;
    double time_1t_ms = 0.0;
    double time_4t_ms = 0.0;
    double speedup_4t = 1.0;
    bool combined_grid_certified = false;
};

namespace detail {

using northstar::oracle::ConcreteStepKind;
using northstar::oracle::FlowpipeSegment;
using northstar::oracle::HybridAutomaton;
using northstar::oracle::HybridBadRegion;
using northstar::oracle::HybridBox;
using northstar::oracle::HybridCertificate;
using northstar::oracle::HybridConcreteStep;
using northstar::oracle::HybridEdge;
using northstar::oracle::HybridMode;
using northstar::oracle::HybridStatus;
using northstar::oracle::IntervalV10;
using northstar::oracle::iv10_add;
using northstar::oracle::iv10_mul;
using northstar::oracle::v10_add_down;
using northstar::oracle::v10_add_up;
using northstar::oracle::v10_div_down;
using northstar::oracle::v10_div_up;
using northstar::oracle::v10_sub_down;
using northstar::oracle::v10_sub_up;

inline HybridBox box_hull(const HybridBox& a, const HybridBox& b, int dim) {
    HybridBox out;
    out.lo.resize(static_cast<std::size_t>(dim));
    out.hi.resize(static_cast<std::size_t>(dim));
    for (int i = 0; i < dim; ++i) {
        out.lo[static_cast<std::size_t>(i)] = std::min(a.lo[static_cast<std::size_t>(i)], b.lo[static_cast<std::size_t>(i)]);
        out.hi[static_cast<std::size_t>(i)] = std::max(a.hi[static_cast<std::size_t>(i)], b.hi[static_cast<std::size_t>(i)]);
    }
    return out;
}

inline bool compute_flowpipe_segment(const HybridAutomaton& ha,
                                     int mode_id,
                                     const HybridBox& x_start,
                                     double t_start,
                                     double t_end,
                                     FlowpipeSegment& seg_out) {
    const int d = ha.dim;
    const auto& mode = ha.modes[static_cast<std::size_t>(mode_id)];
    double dt_lo = v10_sub_down(t_end, t_start);
    double dt_hi = v10_sub_up(t_end, t_start);
    if (dt_lo <= 0.0) return false;
    IntervalV10 iv_dt{dt_lo, dt_hi};
    IntervalV10 iv_0_dt{0.0, dt_hi};

    // 1. Find Picard-Lindelof a-priori enclosure B such that x_start + [0, dt]*(A*B + b) <= B.
    HybridBox f0 = northstar::oracle::detail_v10::iv_affine_map(mode.A, x_start, mode.b, d);
    HybridBox B;
    B.lo.resize(static_cast<std::size_t>(d));
    B.hi.resize(static_cast<std::size_t>(d));
    for (int i = 0; i < d; ++i) {
        IntervalV10 fi{f0.lo[static_cast<std::size_t>(i)], f0.hi[static_cast<std::size_t>(i)]};
        IntervalV10 xs{x_start.lo[static_cast<std::size_t>(i)], x_start.hi[static_cast<std::size_t>(i)]};
        IntervalV10 est = iv10_add(xs, iv10_mul(iv_0_dt, fi));
        double span = std::max(1e-6, est.hi - est.lo);
        B.lo[static_cast<std::size_t>(i)] = v10_sub_down(est.lo, 0.15 * span);
        B.hi[static_cast<std::size_t>(i)] = v10_add_up(est.hi, 0.15 * span);
    }

    bool enclosed = false;
    for (int iter = 0; iter < 24; ++iter) {
        HybridBox fB = northstar::oracle::detail_v10::iv_affine_map(mode.A, B, mode.b, d);
        bool ok = true;
        HybridBox next_B = B;
        for (int i = 0; i < d; ++i) {
            IntervalV10 fi{fB.lo[static_cast<std::size_t>(i)], fB.hi[static_cast<std::size_t>(i)]};
            IntervalV10 xs{x_start.lo[static_cast<std::size_t>(i)], x_start.hi[static_cast<std::size_t>(i)]};
            IntervalV10 pic = iv10_add(xs, iv10_mul(iv_0_dt, fi));
            if (pic.lo < B.lo[static_cast<std::size_t>(i)] || pic.hi > B.hi[static_cast<std::size_t>(i)]) {
                ok = false;
                double lo_n = std::min(B.lo[static_cast<std::size_t>(i)], pic.lo);
                double hi_n = std::max(B.hi[static_cast<std::size_t>(i)], pic.hi);
                double span = std::max(1e-6, hi_n - lo_n);
                next_B.lo[static_cast<std::size_t>(i)] = v10_sub_down(lo_n, 0.20 * span);
                next_B.hi[static_cast<std::size_t>(i)] = v10_add_up(hi_n, 0.20 * span);
            }
        }
        if (ok) {
            enclosed = true;
            break;
        }
        B = std::move(next_B);
    }
    if (!enclosed) return false;

    // 2. Compute outward-rounded 2nd-order Taylor-model endpoint x_end.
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

    HybridBox fB = northstar::oracle::detail_v10::iv_affine_map(mode.A, B, mode.b, d);
    std::vector<IntervalV10> zero_c(static_cast<std::size_t>(d), {0.0, 0.0});
    HybridBox A2_fB = northstar::oracle::detail_v10::iv_mat_vec_add(ivA2, fB, zero_c, d);
    HybridBox taylor_main = northstar::oracle::detail_v10::iv_mat_vec_add(ivM, x_start, ivC, d);

    HybridBox x_end;
    x_end.lo.resize(static_cast<std::size_t>(d));
    x_end.hi.resize(static_cast<std::size_t>(d));
    for (int i = 0; i < d; ++i) {
        IntervalV10 rem = iv10_mul(iv_dt3_sixth, {A2_fB.lo[static_cast<std::size_t>(i)], A2_fB.hi[static_cast<std::size_t>(i)]});
        IntervalV10 end_iv = iv10_add({taylor_main.lo[static_cast<std::size_t>(i)], taylor_main.hi[static_cast<std::size_t>(i)]}, rem);
        x_end.lo[static_cast<std::size_t>(i)] = end_iv.lo;
        x_end.hi[static_cast<std::size_t>(i)] = end_iv.hi;
    }

    seg_out.mode = mode_id;
    seg_out.t_start = t_start;
    seg_out.t_end = t_end;
    seg_out.x_start = x_start;
    seg_out.enclosure = std::move(B);
    seg_out.x_end = std::move(x_end);
    return true;
}

// Propagate a tube from (init_mode, init_box, t0) with guard-crossing aggregation.
// Returns true if all generated segments avoid BAD regions; false if a BAD overlap occurs.
inline bool propagate_flowpipe_from_box(const HybridAutomaton& ha,
                                        int start_mode,
                                        const HybridBox& start_box,
                                        double step_dt,
                                        std::vector<FlowpipeSegment>& out_segments,
                                        int max_tubes = 32) {
    struct TubeTask {
        int mode;
        double t_start;
        HybridBox box;
    };

    const int d = ha.dim;
    std::queue<TubeTask> q;
    q.push({start_mode, 0.0, start_box});
    int tubes_processed = 0;

    while (!q.empty()) {
        if (++tubes_processed > max_tubes) return false;
        TubeTask task = std::move(q.front());
        q.pop();

        // Check if an existing segment already covers this (mode, t_start, box)
        bool already_covered = false;
        for (const auto& existing : out_segments) {
            if (existing.mode == task.mode &&
                existing.t_start <= task.t_start + 1e-12 &&
                northstar::oracle::detail_v10::box_contains_box(existing.x_start, task.box, d, 0.0)) {
                already_covered = true;
                break;
            }
        }
        if (already_covered) continue;

        double t_cur = task.t_start;
        HybridBox cur_box = task.box;

        // Per-outgoing-edge aggregated reset image for this tube.
        struct EdgeAgg {
            bool hit = false;
            double first_t = 0.0;
            HybridBox reset_hull;
        };
        std::vector<EdgeAgg> edge_aggs(ha.edges.size());

        while (t_cur < ha.horizon_T - 1e-12) {
            double t_next = std::min(ha.horizon_T, t_cur + step_dt);
            FlowpipeSegment seg;
            if (!compute_flowpipe_segment(ha, task.mode, cur_box, t_cur, t_next, seg)) {
                return false;
            }

            // Check BAD overlap
            for (const auto& br : ha.bad_regions) {
                if (br.mode != -1 && br.mode != seg.mode) continue;
                if (!northstar::oracle::detail_v10::box_strictly_disjoint(seg.enclosure, br.box, d)) {
                    return false;
                }
            }

            // Accumulate outgoing guard intersections
            for (std::size_t ei = 0; ei < ha.edges.size(); ++ei) {
                const auto& edge = ha.edges[ei];
                if (edge.from_mode != seg.mode) continue;
                HybridBox g_inter;
                if (northstar::oracle::detail_v10::box_intersects(seg.enclosure, edge.guard_box, d, &g_inter)) {
                    HybridBox r_img = northstar::oracle::detail_v10::iv_affine_map(edge.reset_A, g_inter, edge.reset_b, d);
                    if (!edge_aggs[ei].hit) {
                        edge_aggs[ei].hit = true;
                        edge_aggs[ei].first_t = seg.t_start;
                        edge_aggs[ei].reset_hull = std::move(r_img);
                    } else {
                        edge_aggs[ei].reset_hull = box_hull(edge_aggs[ei].reset_hull, r_img, d);
                    }
                }
            }

            out_segments.push_back(seg);

            // Check continuous continuation inside mode invariant
            HybridBox cont_box;
            if (!northstar::oracle::detail_v10::box_intersects(seg.x_end, ha.modes[static_cast<std::size_t>(task.mode)].inv_box, d, &cont_box)) {
                break; // Left mode invariant cleanly!
            }
            cur_box = std::move(cont_box);
            t_cur = t_next;
        }

        // Enqueue aggregated mode-switch tubes
        for (std::size_t ei = 0; ei < ha.edges.size(); ++ei) {
            if (edge_aggs[ei].hit && edge_aggs[ei].first_t < ha.horizon_T - 1e-12) {
                q.push({ha.edges[ei].to_mode, edge_aggs[ei].first_t, std::move(edge_aggs[ei].reset_hull)});
            }
        }
    }
    return true;
}

// Concrete RK4 hybrid counterexample search.
inline bool search_concrete_counterexample(const HybridAutomaton& ha, HybridCertificate& cert_out) {
    const int d = ha.dim;
    static constexpr uint64_t kPrimes[8] = {2, 3, 5, 7, 11, 13, 17, 19};
    const uint64_t num_candidates = 64;
    const double h = 0.01;
    const int max_steps = static_cast<int>(std::ceil(ha.horizon_T / h));

    for (uint64_t ci = 0; ci < num_candidates; ++ci) {
        std::vector<double> x0(static_cast<std::size_t>(d));
        if (ci == 0) {
            for (int i = 0; i < d; ++i) x0[static_cast<std::size_t>(i)] = 0.5 * (ha.init_box.lo[static_cast<std::size_t>(i)] + ha.init_box.hi[static_cast<std::size_t>(i)]);
        } else if (ci <= (1ULL << std::min(d, 4))) {
            uint64_t mask = ci - 1ULL;
            for (int i = 0; i < d; ++i) {
                x0[static_cast<std::size_t>(i)] = ((mask >> i) & 1ULL) ? ha.init_box.hi[static_cast<std::size_t>(i)]
                                                                       : ha.init_box.lo[static_cast<std::size_t>(i)];
            }
        } else {
            for (int i = 0; i < d; ++i) {
                double u = northstar::oracle::detail_v10::halton_v10(ci, kPrimes[i]);
                x0[static_cast<std::size_t>(i)] = ha.init_box.lo[static_cast<std::size_t>(i)] +
                                                  u * (ha.init_box.hi[static_cast<std::size_t>(i)] - ha.init_box.lo[static_cast<std::size_t>(i)]);
            }
        }

        int cur_mode = ha.init_mode;
        std::vector<double> x = x0;
        std::vector<HybridConcreteStep> steps;
        double acc_flow = 0.0;
        double elapsed = 0.0;
        int jumps = 0;

        for (int s = 0; s < max_steps && elapsed < ha.horizon_T - 1e-12; ++s) {
            if (northstar::oracle::detail_v10::is_in_bad(ha, cur_mode, x, 0.0)) {
                if (acc_flow > 0.0) steps.push_back({ConcreteStepKind::FLOW, acc_flow, -1});
                cert_out.status = HybridStatus::UNSAFE;
                cert_out.init_mode = ha.init_mode;
                cert_out.x0 = x0;
                cert_out.steps = std::move(steps);
                return true;
            }

            // Check if any outgoing guard is satisfied
            int fire_edge = -1;
            for (std::size_t ei = 0; ei < ha.edges.size(); ++ei) {
                if (ha.edges[ei].from_mode == cur_mode &&
                    northstar::oracle::detail_v10::box_contains_point(ha.edges[ei].guard_box, x, d, 0.0) &&
                    jumps < 16) {
                    fire_edge = static_cast<int>(ei);
                    break;
                }
            }
            if (fire_edge >= 0) {
                if (acc_flow > 0.0) {
                    steps.push_back({ConcreteStepKind::FLOW, acc_flow, -1});
                    acc_flow = 0.0;
                }
                const auto& edge = ha.edges[static_cast<std::size_t>(fire_edge)];
                std::vector<double> nx(static_cast<std::size_t>(d), 0.0);
                for (int i = 0; i < d; ++i) {
                    double sum = edge.reset_b[static_cast<std::size_t>(i)];
                    for (int j = 0; j < d; ++j) sum += edge.reset_A[static_cast<std::size_t>(i * d + j)] * x[static_cast<std::size_t>(j)];
                    nx[static_cast<std::size_t>(i)] = sum;
                }
                x = std::move(nx);
                cur_mode = edge.to_mode;
                steps.push_back({ConcreteStepKind::JUMP, 0.0, fire_edge});
                ++jumps;
                if (northstar::oracle::detail_v10::is_in_bad(ha, cur_mode, x, 0.0)) {
                    cert_out.status = HybridStatus::UNSAFE;
                    cert_out.init_mode = ha.init_mode;
                    cert_out.x0 = x0;
                    cert_out.steps = std::move(steps);
                    return true;
                }
                continue;
            }

            double dt_step = std::min(h, ha.horizon_T - elapsed);
            x = northstar::oracle::detail_v10::rk4_step(ha.modes[static_cast<std::size_t>(cur_mode)], x, dt_step, d);
            acc_flow += dt_step;
            elapsed += dt_step;
            if (!northstar::oracle::detail_v10::box_contains_point(ha.modes[static_cast<std::size_t>(cur_mode)].inv_box, x, d, 1e-4)) {
                break;
            }
        }
        if (northstar::oracle::detail_v10::is_in_bad(ha, cur_mode, x, 0.0)) {
            if (acc_flow > 0.0) steps.push_back({ConcreteStepKind::FLOW, acc_flow, -1});
            cert_out.status = HybridStatus::UNSAFE;
            cert_out.init_mode = ha.init_mode;
            cert_out.x0 = x0;
            cert_out.steps = std::move(steps);
            return true;
        }
    }
    return false;
}

inline std::vector<double> eye2() { return {1.0, 0.0, 0.0, 1.0}; }
inline std::vector<double> zero2() { return {0.0, 0.0}; }

// 1. AI Rack Liquid-Cooling Thermostat Hysteresis [55C, 75C] (SAFE: T <= 85C)
inline HybridBenchmark make_ai_rack_thermostat_safe() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 2;
    ha.horizon_T = 10.0;
    ha.init_mode = 0;
    ha.init_box = {{62.0, 34.0}, {64.0, 36.0}};

    // Mode 0: LOW_FLOW (rack heats toward ~80C)
    HybridMode m0;
    m0.name = "LOW_FLOW";
    m0.A = {-0.15, 0.10, 0.10, -0.25};
    m0.b = {12.0, 5.0};
    m0.inv_box = {{20.0, 10.0}, {75.0, 80.0}};

    // Mode 1: HIGH_FLOW (liquid cooling pulls rack down toward ~45C)
    HybridMode m1;
    m1.name = "HIGH_FLOW";
    m1.A = {-0.45, 0.20, 0.10, -0.35};
    m1.b = {14.0, 6.0};
    m1.inv_box = {{55.0, 10.0}, {84.0, 80.0}};

    ha.modes = {m0, m1};
    ha.edges = {
        {"COOL_ON", 0, 1, {{74.0, 10.0}, {75.5, 80.0}}, eye2(), zero2()},
        {"COOL_LOW", 1, 0, {{54.5, 10.0}, {56.0, 80.0}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{85.0, -100.0}, {200.0, 200.0}}}
    };

    return {"HYB-AI-Rack-Thermostat-Safe", "AI-Infrastructure/Thermal", 0.05, std::move(ha), HybridStatus::SAFE};
}

// 2. BESS 3-Mode Charge/Idle/Discharge SoC [20%, 90%] Hysteresis (SAFE: SoC in [10%, 95%])
inline HybridBenchmark make_bess_charge_discharge_safe() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 3;
    ha.horizon_T = 8.0;
    ha.init_mode = 0;
    ha.init_box = {{68.0, -0.05}, {70.0, 0.05}};

    // Mode 0: CHARGE
    HybridMode m0;
    m0.name = "CHARGE";
    m0.A = {-0.02, 0.0, 0.0, -0.50};
    m0.b = {10.0, 0.20};
    m0.inv_box = {{15.0, -5.0}, {88.0, 5.0}};

    // Mode 1: IDLE
    HybridMode m1;
    m1.name = "IDLE";
    m1.A = {-0.08, 0.0, 0.0, -0.80};
    m1.b = {4.0, 0.0};
    m1.inv_box = {{80.0, -5.0}, {90.0, 5.0}};

    // Mode 2: DISCHARGE
    HybridMode m2;
    m2.name = "DISCHARGE";
    m2.A = {-0.02, 0.0, 0.0, -0.50};
    m2.b = {-7.5, -0.20};
    m2.inv_box = {{22.0, -5.0}, {90.0, 5.0}};

    ha.modes = {m0, m1, m2};
    ha.edges = {
        {"TO_IDLE", 0, 1, {{87.0, -5.0}, {88.5, 5.0}}, eye2(), zero2()},
        {"TO_DISCHARGE", 1, 2, {{80.0, -5.0}, {83.0, 5.0}}, eye2(), zero2()},
        {"TO_CHARGE", 2, 0, {{21.5, -5.0}, {23.0, 5.0}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{-50.0, -100.0}, {10.0, 100.0}}},
        {-1, {{95.0, -100.0}, {150.0, 100.0}}}
    };

    return {"HYB-BESS-ChargeDischarge-Safe", "Energy/BESS-Storage", 0.05, std::move(ha), HybridStatus::SAFE};
}

// 3. Adaptive Cruise Control (ACC) Braking/Cruise Headway Safety (SAFE: d >= 5.0 m)
inline HybridBenchmark make_acc_braking_cruise_safe() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 2;
    ha.horizon_T = 6.0;
    ha.init_mode = 0;
    ha.init_box = {{31.0, 1.8}, {32.5, 2.2}};

    // x0 = headway d (m), x1 = closing speed v_rel (m/s)
    // Mode 0: CRUISE (gently closing in)
    HybridMode m0;
    m0.name = "CRUISE";
    m0.A = {0.0, -1.0, 0.0, -0.30};
    m0.b = {0.0, 1.2};
    m0.inv_box = {{24.0, -10.0}, {120.0, 15.0}};

    // Mode 1: BRAKE (strong deceleration, headway recovers!)
    HybridMode m1;
    m1.name = "BRAKE";
    m1.A = {0.0, -1.0, 0.0, -0.90};
    m1.b = {0.0, -3.6};
    m1.inv_box = {{5.5, -10.0}, {120.0, 15.0}};

    ha.modes = {m0, m1};
    ha.edges = {
        {"ENGAGE_BRAKE", 0, 1, {{24.0, -10.0}, {25.5, 15.0}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{-100.0, -100.0}, {5.0, 100.0}}}
    };

    return {"HYB-ACC-Braking-Cruise-Safe", "Automotive/ACC-Safety", 0.04, std::move(ha), HybridStatus::SAFE};
}

// 4. Microgrid Island-Reconnect Frequency-Droop Switching (SAFE: |df| <= 0.50 Hz)
inline HybridBenchmark make_microgrid_island_reconnect_safe() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 2;
    ha.horizon_T = 6.0;
    ha.init_mode = 0;
    ha.init_box = {{0.18, -0.02}, {0.22, 0.02}};

    // x0 = df (Hz), x1 = P_droop (pu)
    // Mode 0: ISLAND_DROOP
    HybridMode m0;
    m0.name = "ISLAND_DROOP";
    m0.A = {-1.2, -0.8, 1.5, -1.0};
    m0.b = {0.06, 0.0};
    m0.inv_box = {{-0.45, -1.5}, {0.45, 1.5}};

    // Mode 1: GRID_RECONNECT (tight grid stiffness)
    HybridMode m1;
    m1.name = "GRID_RECONNECT";
    m1.A = {-2.5, -0.5, 1.0, -2.0};
    m1.b = {0.0, 0.0};
    m1.inv_box = {{-0.45, -1.5}, {0.45, 1.5}};

    ha.modes = {m0, m1};
    ha.edges = {
        {"SYNC_RECONNECT", 0, 1, {{-0.06, -0.35}, {0.06, 0.35}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{0.50, -10.0}, {10.0, 10.0}}},
        {-1, {{-10.0, -10.0}, {-0.50, 10.0}}}
    };

    return {"HYB-Microgrid-Island-Reconnect-Safe", "Energy/Microgrid-Control", 0.04, std::move(ha), HybridStatus::SAFE};
}

// 5. Thermostat Lag Overheat Bug (UNSAFE: enters T_rack >= 85C after delayed mode switch!)
inline HybridBenchmark make_thermostat_lag_overheat_bug() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 2;
    ha.horizon_T = 10.0;
    ha.init_mode = 0;
    ha.init_box = {{68.0, 35.0}, {70.0, 37.0}};

    // Mode 0: LOW_FLOW (threshold set too high at 81C)
    HybridMode m0;
    m0.name = "LOW_FLOW";
    m0.A = {-0.10, 0.10, 0.10, -0.20};
    m0.b = {13.0, 5.0};
    m0.inv_box = {{20.0, 10.0}, {83.0, 80.0}};

    // Mode 1: COOL_LAG (valve opening delay allows temperature to overshoot 85C!)
    HybridMode m1;
    m1.name = "COOL_LAG";
    m1.A = {-0.05, 0.05, 0.05, -0.15};
    m1.b = {6.5, 2.5};
    m1.inv_box = {{20.0, 10.0}, {95.0, 80.0}};

    ha.modes = {m0, m1};
    ha.edges = {
        {"TRIGGER_LAG", 0, 1, {{81.0, 10.0}, {83.0, 80.0}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{85.0, -100.0}, {200.0, 200.0}}}
    };

    return {"HYB-Thermostat-Lag-Overheat-Bug", "AI-Infrastructure/Thermal", 0.05, std::move(ha), HybridStatus::UNSAFE};
}

// 6. BESS Overdischarge Bug (UNSAFE: missing low-SoC cutoff crosses SoC <= 10%!)
inline HybridBenchmark make_bess_overdischarge_bug() {
    HybridAutomaton ha;
    ha.dim = 2;
    ha.num_modes = 2;
    ha.horizon_T = 8.0;
    ha.init_mode = 0;
    ha.init_box = {{35.0, -0.1}, {37.0, 0.1}};

    // Mode 0: NORMAL_DISCHARGE
    HybridMode m0;
    m0.name = "NORMAL_DISCHARGE";
    m0.A = {-0.02, 0.0, 0.0, -0.50};
    m0.b = {-6.0, -0.2};
    m0.inv_box = {{20.0, -5.0}, {100.0, 5.0}};

    // Mode 1: SURGE_DISCHARGE (missing low-SoC cutoff!)
    HybridMode m1;
    m1.name = "SURGE_DISCHARGE";
    m1.A = {-0.02, 0.0, 0.0, -0.50};
    m1.b = {-9.0, -0.3};
    m1.inv_box = {{0.0, -5.0}, {100.0, 5.0}};

    ha.modes = {m0, m1};
    ha.edges = {
        {"SURGE_LOAD", 0, 1, {{20.0, -5.0}, {22.0, 5.0}}, eye2(), zero2()}
    };
    ha.bad_regions = {
        {-1, {{-50.0, -100.0}, {10.0, 100.0}}}
    };

    return {"HYB-BESS-Overdischarge-Bug", "Energy/BESS-Storage", 0.05, std::move(ha), HybridStatus::UNSAFE};
}

} // namespace detail

inline std::vector<HybridBenchmark> build_hybrid_benchmark_suite() {
    return {
        detail::make_ai_rack_thermostat_safe(),
        detail::make_bess_charge_discharge_safe(),
        detail::make_acc_braking_cruise_safe(),
        detail::make_microgrid_island_reconnect_safe(),
        detail::make_thermostat_lag_overheat_bug(),
        detail::make_bess_overdischarge_bug(),
    };
}

inline HybridVerifyResult verify_hybrid_benchmark(const HybridBenchmark& bench) {
    auto t0 = std::chrono::steady_clock::now();

    northstar::oracle::HybridCertificate cert;
    std::vector<northstar::oracle::FlowpipeSegment> segs;
    bool flow_safe = detail::propagate_flowpipe_from_box(
        bench.ha, bench.ha.init_mode, bench.ha.init_box, bench.step_dt, segs);

    if (flow_safe) {
        cert.status = northstar::oracle::HybridStatus::SAFE;
        cert.segments = std::move(segs);
    } else {
        if (!detail::search_concrete_counterexample(bench.ha, cert)) {
            cert.status = northstar::oracle::HybridStatus::SAFE;
            cert.segments = std::move(segs);
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    auto rep = northstar::oracle::verify_hybrid_certificate(bench.ha, cert);

    HybridVerifyResult r;
    r.name = bench.name;
    r.domain = bench.domain;
    r.status = cert.status;
    r.certified = rep.ok;
    r.oracle_reason = rep.reason;
    r.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    r.num_modes = static_cast<uint64_t>(bench.ha.num_modes);
    r.segments_checked = rep.segments_checked;
    r.mode_switches_checked = rep.mode_switches_checked;
    r.rk4_trajectories_checked = rep.rk4_trajectories_checked;
    r.rk4_unsound_count = rep.rk4_unsound_count;
    r.bad_time = rep.bad_time;
    r.certificate = std::move(cert);
    return r;
}

// 4-Core OpenMP Multi-Initial-Box Flowpipe Refinement Benchmark
inline HybridOmpRefinementResult run_hybrid_omp_refinement(int grid_per_axis = 16, int num_threads = 4) {
    HybridOmpRefinementResult res;
    auto base = detail::make_ai_rack_thermostat_safe();
    // Wider initial uncertainty box refined into grid_per_axis x grid_per_axis sub-boxes
    base.ha.init_box = {{58.0, 30.0}, {66.0, 40.0}};
    base.ha.horizon_T = 10.0;
    const double dt = 0.05;

    const int nx = std::max(2, grid_per_axis);
    const int ny = std::max(2, grid_per_axis);
    const int total = nx * ny;
    res.total_boxes = static_cast<uint64_t>(total);

    std::vector<northstar::oracle::HybridBox> sub_boxes;
    sub_boxes.reserve(static_cast<std::size_t>(total));
    double dx = (base.ha.init_box.hi[0] - base.ha.init_box.lo[0]) / static_cast<double>(nx);
    double dy = (base.ha.init_box.hi[1] - base.ha.init_box.lo[1]) / static_cast<double>(ny);
    for (int ix = 0; ix < nx; ++ix) {
        double xlo = base.ha.init_box.lo[0] + static_cast<double>(ix) * dx;
        double xhi = (ix + 1 == nx) ? base.ha.init_box.hi[0] : (base.ha.init_box.lo[0] + static_cast<double>(ix + 1) * dx);
        for (int iy = 0; iy < ny; ++iy) {
            double ylo = base.ha.init_box.lo[1] + static_cast<double>(iy) * dy;
            double yhi = (iy + 1 == ny) ? base.ha.init_box.hi[1] : (base.ha.init_box.lo[1] + static_cast<double>(iy + 1) * dy);
            sub_boxes.push_back({{xlo, ylo}, {xhi, yhi}});
        }
    }

    auto run_pass = [&](int threads, uint64_t& cert_cnt, uint64_t& seg_cnt) -> double {
        std::vector<uint8_t> ok_flags(static_cast<std::size_t>(total), 0);
        std::vector<uint64_t> seg_counts(static_cast<std::size_t>(total), 0);

        auto t0 = std::chrono::steady_clock::now();
#ifdef _OPENMP
        #pragma omp parallel for schedule(dynamic, 4) num_threads(threads)
#endif
        for (int idx = 0; idx < total; ++idx) {
            auto local_ha = base.ha;
            local_ha.init_box = sub_boxes[static_cast<std::size_t>(idx)];
            std::vector<northstar::oracle::FlowpipeSegment> segs;
            if (detail::propagate_flowpipe_from_box(local_ha, local_ha.init_mode, local_ha.init_box, dt, segs)) {
                northstar::oracle::HybridCertificate c;
                c.status = northstar::oracle::HybridStatus::SAFE;
                c.segments = std::move(segs);
                auto rep = northstar::oracle::verify_hybrid_certificate(local_ha, c);
                if (rep.ok) {
                    ok_flags[static_cast<std::size_t>(idx)] = 1;
                    seg_counts[static_cast<std::size_t>(idx)] = rep.segments_checked;
                }
            }
        }
        auto t1 = std::chrono::steady_clock::now();

        cert_cnt = 0;
        seg_cnt = 0;
        for (int idx = 0; idx < total; ++idx) {
            cert_cnt += ok_flags[static_cast<std::size_t>(idx)];
            seg_cnt += seg_counts[static_cast<std::size_t>(idx)];
        }
        return std::chrono::duration<double, std::milli>(t1 - t0).count();
    };

    uint64_t c1 = 0, s1 = 0, c4 = 0, s4 = 0;
    res.time_1t_ms = run_pass(1, c1, s1);
    res.time_4t_ms = run_pass(num_threads, c4, s4);
    res.certified_boxes = std::min(c1, c4);
    res.total_segments = s4;
    res.speedup_4t = (res.time_4t_ms > 1e-9) ? (res.time_1t_ms / res.time_4t_ms) : 1.0;

    // Also verify a combined 2x2 init_grid multi-box certificate through the frozen oracle.
    {
        auto comb_ha = base.ha;
        northstar::oracle::HybridCertificate comb;
        comb.status = northstar::oracle::HybridStatus::SAFE;
        double mx = 0.5 * (comb_ha.init_box.lo[0] + comb_ha.init_box.hi[0]);
        double my = 0.5 * (comb_ha.init_box.lo[1] + comb_ha.init_box.hi[1]);
        comb.init_grid = {
            {comb_ha.init_box.lo[0], mx, comb_ha.init_box.hi[0]},
            {comb_ha.init_box.lo[1], my, comb_ha.init_box.hi[1]}
        };
        bool all_ok = true;
        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                northstar::oracle::HybridBox cell{
                    {comb.init_grid[0][static_cast<std::size_t>(ix)], comb.init_grid[1][static_cast<std::size_t>(iy)]},
                    {comb.init_grid[0][static_cast<std::size_t>(ix + 1)], comb.init_grid[1][static_cast<std::size_t>(iy + 1)]}
                };
                if (!detail::propagate_flowpipe_from_box(comb_ha, comb_ha.init_mode, cell, dt, comb.segments)) {
                    all_ok = false;
                }
            }
        }
        auto rep = northstar::oracle::verify_hybrid_certificate(comb_ha, comb);
        res.combined_grid_certified = all_ok && rep.ok;
    }

    return res;
}

} // namespace northstar::hybrid_verify

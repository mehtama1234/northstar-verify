#include "northstar_verify_cabi.h"

#include "../oracle/auflia_fp_oracle.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/ltl_hybrid_oracle.hpp"
#include "../oracle/nn_timed_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../oracle/sos_pctl_oracle.hpp"
#include "../solvers/v10_certified_lra_simplex.hpp"
#include "../solvers/v13_certified_nra_interval.hpp"
#include "../solvers/v14_kinduction_infinite.hpp"
#include "../solvers/v15_certified_euf.hpp"
#include "../solvers/v16_certified_lia_bnb.hpp"
#include "../solvers/v17_qf_auflia.hpp"
#include "../solvers/v18_fp_interval_affine.hpp"
#include "../solvers/v19_nn_crown_verify.hpp"
#include "../solvers/v20_timed_automata_dbm.hpp"
#include "../solvers/v21_sos_lyapunov.hpp"
#include "../solvers/v22_dtmc_pctl.hpp"
#include "../solvers/v23_ltl_buchi.hpp"
#include "../solvers/v24_hybrid_flowpipe.hpp"
#include "../solvers/v4_cdcl_inproc.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

extern "C" {

const char* ns_verify_version(void) {
    return "10.0.0";
}

int ns_verify_abi_version(void) {
    return 10;
}

int ns_verify_sat_cnf(int num_vars,
                      int num_clauses,
                      const int* clause_lits,
                      const int* clause_offsets,
                      int* out_model,
                      int* out_certified,
                      uint64_t* out_drat_steps) {
    if (out_certified) *out_certified = 0;
    if (out_drat_steps) *out_drat_steps = 0;

    if (num_vars <= 0 || num_clauses < 0 || !clause_offsets) {
        return NS_STATUS_UNKNOWN;
    }
    if (num_clauses > 0 && !clause_lits) {
        return NS_STATUS_UNKNOWN;
    }

    northstar::oracle::CNF cnf;
    cnf.num_vars = num_vars;
    cnf.clauses.reserve(static_cast<std::size_t>(num_clauses));
    for (int i = 0; i < num_clauses; ++i) {
        int beg = clause_offsets[i];
        int end = clause_offsets[i + 1];
        if (beg < 0 || end < beg) {
            return NS_STATUS_UNKNOWN;
        }
        std::vector<int> cl;
        cl.reserve(static_cast<std::size_t>(end - beg));
        for (int j = beg; j < end; ++j) {
            int lit = clause_lits[j];
            if (lit == 0 || std::abs(lit) > num_vars) {
                return NS_STATUS_UNKNOWN;
            }
            cl.push_back(lit);
        }
        cnf.clauses.push_back(std::move(cl));
    }

    northstar::solvers::SolverV4Config cfg;
    cfg.emit_drat_proof = true;
    northstar::solvers::CdclV4InprocSolver solver;
    auto res = solver.solve(cnf, cfg, 15000.0);

    if (res.status == northstar::oracle::SolveStatus::SAT) {
        bool ok = northstar::oracle::verify_sat_model(cnf, res.model);
        if (out_certified) *out_certified = ok ? 1 : 0;
        if (ok && out_model) {
            for (int v = 1; v <= num_vars; ++v) {
                out_model[v - 1] = res.model[static_cast<std::size_t>(v)];
            }
        }
        return NS_STATUS_SAT;
    }

    if (res.status == northstar::oracle::SolveStatus::UNSAT) {
        northstar::oracle::DratCheckStats stats;
        bool ok = northstar::oracle::verify_drat_proof(cnf, res.drat_proof, &stats);
        if (out_certified) *out_certified = ok ? 1 : 0;
        if (out_drat_steps) *out_drat_steps = stats.total_steps;
        return NS_STATUS_UNSAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_lra_feasibility(int num_vars,
                              int num_constraints,
                              const double* A_rowmajor,
                              const double* b,
                              double* out_x,
                              double* out_farkas_y,
                              int* out_certified) {
    if (out_certified) *out_certified = 0;
    if (num_vars <= 0 || num_constraints <= 0 || !A_rowmajor || !b) {
        return NS_STATUS_UNKNOWN;
    }

    northstar::oracle::LraInstance inst;
    inst.num_vars = num_vars;
    inst.A.assign(static_cast<std::size_t>(num_constraints),
                  std::vector<double>(static_cast<std::size_t>(num_vars), 0.0));
    inst.b.assign(static_cast<std::size_t>(num_constraints), 0.0);

    for (int i = 0; i < num_constraints; ++i) {
        inst.b[static_cast<std::size_t>(i)] = b[i];
        for (int j = 0; j < num_vars; ++j) {
            inst.A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] =
                A_rowmajor[static_cast<std::size_t>(i) * static_cast<std::size_t>(num_vars) +
                           static_cast<std::size_t>(j)];
        }
    }

    auto res = northstar::lra::solve_and_certify_lra("cabi_lra", inst, false);
    if (out_certified) *out_certified = res.certified ? 1 : 0;

    if (res.status == northstar::lra::LraStatus::SAT) {
        if (out_x && static_cast<int>(res.primal_x.size()) == num_vars) {
            for (int j = 0; j < num_vars; ++j) {
                out_x[j] = res.primal_x[static_cast<std::size_t>(j)];
            }
        }
        return NS_STATUS_SAT;
    }

    if (res.status == northstar::lra::LraStatus::UNSAT) {
        if (out_farkas_y && static_cast<int>(res.dual_y.size()) == num_constraints) {
            for (int i = 0; i < num_constraints; ++i) {
                out_farkas_y[i] = res.dual_y[static_cast<std::size_t>(i)];
            }
        }
        return NS_STATUS_UNSAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_nra_lyapunov_safe(double x_lo,
                                double x_hi,
                                double y_lo,
                                double y_hi,
                                int* out_certified,
                                uint64_t* out_leaf_count,
                                double* out_max_sup,
                                double* out_witness_xy) {
    if (out_certified) *out_certified = 0;
    if (out_leaf_count) *out_leaf_count = 0;
    if (out_max_sup) *out_max_sup = 0.0;

    if (!std::isfinite(x_lo) || !std::isfinite(x_hi) ||
        !std::isfinite(y_lo) || !std::isfinite(y_hi) ||
        x_lo > x_hi || y_lo > y_hi) {
        return NS_STATUS_UNKNOWN;
    }

    northstar::oracle::NraPoly p;
    p.num_vars = 2;
    p.terms = {
        {-0.5, {{0, 2}}},
        {1.0 / 12.0, {{0, 4}}},
        {-1.0, {{1, 2}}},
        {-0.75, {{0, 1}, {1, 1}}}
    };
    northstar::oracle::NraBox box = {{x_lo, x_hi}, {y_lo, y_hi}};

    auto res = northstar::nra::solve_and_certify_nra("cabi_nra_lyapunov", "Lyapunov", p, box);
    if (out_certified) *out_certified = res.certified ? 1 : 0;

    if (res.status == northstar::nra::NraStatus::UNSAT) {
        if (out_leaf_count) *out_leaf_count = static_cast<uint64_t>(res.leaf_count);
        if (out_max_sup) *out_max_sup = res.max_leaf_sup;
        return NS_STATUS_UNSAT;
    }

    if (res.status == northstar::nra::NraStatus::SAT) {
        if (out_witness_xy && res.witness.size() == 2) {
            out_witness_xy[0] = res.witness[0];
            out_witness_xy[1] = res.witness[1];
        }
        return NS_STATUS_SAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_railway_kinduction(int k,
                                 int* out_certified,
                                 uint64_t* out_base_drat_steps,
                                 uint64_t* out_step_drat_steps) {
    if (out_certified) *out_certified = 0;
    if (out_base_drat_steps) *out_base_drat_steps = 0;
    if (out_step_drat_steps) *out_step_drat_steps = 0;

    if (k < 1 || k > 8) {
        return NS_STATUS_UNKNOWN;
    }

    auto res = northstar::kinduction::prove_railway_kinduction_infinite(k);
    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_base_drat_steps) *out_base_drat_steps = res.base_drat_steps;
    if (out_step_drat_steps) *out_step_drat_steps = res.step_drat_steps;

    return (res.certified && res.base_unsat && res.step_unsat) ? NS_STATUS_UNSAT : NS_STATUS_UNKNOWN;
}

int ns_verify_euf_equiv(int num_terms,
                        const char* const* term_symbols,
                        const int* term_arg_ids,
                        const int* term_arg_offsets,
                        int num_eqs,
                        const int* eq_lhs,
                        const int* eq_rhs,
                        int num_diseqs,
                        const int* diseq_lhs,
                        const int* diseq_rhs,
                        int* out_partition,
                        int* out_certified,
                        uint64_t* out_proof_steps) {
    if (out_certified) *out_certified = 0;
    if (out_proof_steps) *out_proof_steps = 0;

    if (num_terms <= 0 || !term_symbols || !term_arg_offsets || num_eqs < 0 || num_diseqs < 0) {
        return NS_STATUS_UNKNOWN;
    }
    if (num_eqs > 0 && (!eq_lhs || !eq_rhs)) {
        return NS_STATUS_UNKNOWN;
    }
    if (num_diseqs > 0 && (!diseq_lhs || !diseq_rhs)) {
        return NS_STATUS_UNKNOWN;
    }

    northstar::oracle::EufInstance inst;
    inst.terms.reserve(static_cast<std::size_t>(num_terms));
    for (int i = 0; i < num_terms; ++i) {
        if (!term_symbols[i] || term_symbols[i][0] == '\0') {
            return NS_STATUS_UNKNOWN;
        }
        int beg = term_arg_offsets[i];
        int end = term_arg_offsets[i + 1];
        if (beg < 0 || end < beg) {
            return NS_STATUS_UNKNOWN;
        }
        if (end > beg && !term_arg_ids) {
            return NS_STATUS_UNKNOWN;
        }
        northstar::oracle::EufTerm t;
        t.symbol = std::string(term_symbols[i]);
        t.args.reserve(static_cast<std::size_t>(end - beg));
        for (int j = beg; j < end; ++j) {
            int aid = term_arg_ids[j];
            if (aid < 0 || aid >= num_terms) {
                return NS_STATUS_UNKNOWN;
            }
            t.args.push_back(aid);
        }
        inst.terms.push_back(std::move(t));
    }

    inst.equalities.reserve(static_cast<std::size_t>(num_eqs));
    for (int i = 0; i < num_eqs; ++i) {
        if (eq_lhs[i] < 0 || eq_lhs[i] >= num_terms ||
            eq_rhs[i] < 0 || eq_rhs[i] >= num_terms) {
            return NS_STATUS_UNKNOWN;
        }
        inst.equalities.push_back({eq_lhs[i], eq_rhs[i]});
    }

    inst.disequalities.reserve(static_cast<std::size_t>(num_diseqs));
    for (int i = 0; i < num_diseqs; ++i) {
        if (diseq_lhs[i] < 0 || diseq_lhs[i] >= num_terms ||
            diseq_rhs[i] < 0 || diseq_rhs[i] >= num_terms) {
            return NS_STATUS_UNKNOWN;
        }
        inst.disequalities.push_back({diseq_lhs[i], diseq_rhs[i]});
    }

    auto res = northstar::euf::solve_and_certify_euf("cabi_euf", "CABI", inst);
    if (out_certified) *out_certified = res.certified ? 1 : 0;

    if (res.status == northstar::euf::EufStatus::UNSAT) {
        if (out_proof_steps) *out_proof_steps = static_cast<uint64_t>(res.proof_steps);
        return NS_STATUS_UNSAT;
    }

    if (res.status == northstar::euf::EufStatus::SAT) {
        if (out_partition && static_cast<int>(res.sat_partition.size()) == num_terms) {
            for (int i = 0; i < num_terms; ++i) {
                out_partition[i] = res.sat_partition[static_cast<std::size_t>(i)];
            }
        }
        return NS_STATUS_SAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_lia_branch_bound(int num_vars,
                               int num_constraints,
                               const double* A_rowmajor,
                               const double* b,
                               int64_t* out_x_int,
                               int* out_certified,
                               uint64_t* out_bnb_leaves,
                               uint64_t* out_bnb_nodes) {
    if (out_certified) *out_certified = 0;
    if (out_bnb_leaves) *out_bnb_leaves = 0;
    if (out_bnb_nodes) *out_bnb_nodes = 0;

    if (num_vars <= 0 || num_constraints <= 0 || !A_rowmajor || !b) {
        return NS_STATUS_UNKNOWN;
    }

    northstar::oracle::LraInstance inst;
    inst.num_vars = num_vars;
    inst.A.assign(static_cast<std::size_t>(num_constraints),
                  std::vector<double>(static_cast<std::size_t>(num_vars), 0.0));
    inst.b.assign(static_cast<std::size_t>(num_constraints), 0.0);

    for (int i = 0; i < num_constraints; ++i) {
        inst.b[static_cast<std::size_t>(i)] = b[i];
        for (int j = 0; j < num_vars; ++j) {
            inst.A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] =
                A_rowmajor[static_cast<std::size_t>(i) * static_cast<std::size_t>(num_vars) +
                           static_cast<std::size_t>(j)];
        }
    }

    auto res = northstar::lia::solve_and_certify_lia("cabi_lia", "CABI", inst);
    if (out_certified) *out_certified = res.certified ? 1 : 0;

    if (res.status == northstar::lia::LiaStatus::SAT) {
        if (out_x_int && static_cast<int>(res.integer_x.size()) == num_vars) {
            for (int j = 0; j < num_vars; ++j) {
                out_x_int[j] = res.integer_x[static_cast<std::size_t>(j)];
            }
        }
        return NS_STATUS_SAT;
    }

    if (res.status == northstar::lia::LiaStatus::UNSAT) {
        if (out_bnb_leaves) *out_bnb_leaves = static_cast<uint64_t>(res.leaf_count);
        if (out_bnb_nodes) *out_bnb_nodes = static_cast<uint64_t>(res.leaf_count + res.internal_count);
        return NS_STATUS_UNSAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_auflia(int num_int_vars,
                     int num_terms,
                     const int* term_kinds,
                     const char* const* term_symbols,
                     const int64_t* term_var_or_const,
                     const int* term_arg_ids,
                     const int* term_arg_offsets,
                     int num_eqs,
                     const int* eq_lhs,
                     const int* eq_rhs,
                     int num_diseqs,
                     const int* diseq_lhs,
                     const int* diseq_rhs,
                     int num_lia_rows,
                     const int* lia_term_ids,
                     const int64_t* lia_coeffs,
                     const int* lia_row_offsets,
                     const int64_t* lia_rhs,
                     int64_t* out_term_vals,
                     int* out_certified,
                     uint64_t* out_proof_nodes,
                     uint64_t* out_mccarthy_steps,
                     uint64_t* out_farkas_leaves) {
    if (out_certified) *out_certified = 0;
    if (out_proof_nodes) *out_proof_nodes = 0;
    if (out_mccarthy_steps) *out_mccarthy_steps = 0;
    if (out_farkas_leaves) *out_farkas_leaves = 0;

    if (num_int_vars < 0 || num_terms <= 0 || !term_kinds || !term_symbols ||
        !term_var_or_const || !term_arg_offsets || num_eqs < 0 || num_diseqs < 0 ||
        num_lia_rows < 0) {
        return NS_STATUS_UNKNOWN;
    }
    if (num_eqs > 0 && (!eq_lhs || !eq_rhs)) return NS_STATUS_UNKNOWN;
    if (num_diseqs > 0 && (!diseq_lhs || !diseq_rhs)) return NS_STATUS_UNKNOWN;
    if (num_lia_rows > 0 && (!lia_row_offsets || !lia_rhs)) return NS_STATUS_UNKNOWN;

    northstar::oracle::AufliaInstance inst;
    inst.num_int_vars = num_int_vars;
    inst.terms.reserve(static_cast<std::size_t>(num_terms));
    for (int i = 0; i < num_terms; ++i) {
        northstar::oracle::AufliaTerm t;
        switch (term_kinds[i]) {
            case NS_AUFLIA_INT_VAR:
                t.kind = northstar::oracle::AufliaTermKind::INT_VAR;
                t.int_var_idx = static_cast<int>(term_var_or_const[i]);
                break;
            case NS_AUFLIA_INT_CONST:
                t.kind = northstar::oracle::AufliaTermKind::INT_CONST;
                t.const_val = term_var_or_const[i];
                break;
            case NS_AUFLIA_ARRAY_VAR:
                t.kind = northstar::oracle::AufliaTermKind::ARRAY_VAR;
                break;
            case NS_AUFLIA_UF_APP:
                t.kind = northstar::oracle::AufliaTermKind::UF_APP;
                break;
            case NS_AUFLIA_STORE:
                t.kind = northstar::oracle::AufliaTermKind::STORE;
                break;
            case NS_AUFLIA_SELECT:
                t.kind = northstar::oracle::AufliaTermKind::SELECT;
                break;
            default:
                return NS_STATUS_UNKNOWN;
        }
        if (term_symbols[i]) t.symbol = std::string(term_symbols[i]);
        int beg = term_arg_offsets[i];
        int end = term_arg_offsets[i + 1];
        if (beg < 0 || end < beg) return NS_STATUS_UNKNOWN;
        if (end > beg && !term_arg_ids) return NS_STATUS_UNKNOWN;
        t.args.reserve(static_cast<std::size_t>(end - beg));
        for (int j = beg; j < end; ++j) {
            t.args.push_back(term_arg_ids[j]);
        }
        inst.terms.push_back(std::move(t));
    }

    for (int i = 0; i < num_eqs; ++i) {
        inst.equalities.push_back({eq_lhs[i], eq_rhs[i]});
    }
    for (int i = 0; i < num_diseqs; ++i) {
        inst.disequalities.push_back({diseq_lhs[i], diseq_rhs[i]});
    }
    for (int r = 0; r < num_lia_rows; ++r) {
        int beg = lia_row_offsets[r];
        int end = lia_row_offsets[r + 1];
        if (beg < 0 || end <= beg || !lia_term_ids || !lia_coeffs) return NS_STATUS_UNKNOWN;
        northstar::oracle::AufliaLinConstr lc;
        lc.rhs = lia_rhs[r];
        for (int j = beg; j < end; ++j) {
            lc.term_ids.push_back(lia_term_ids[j]);
            lc.coeffs.push_back(lia_coeffs[j]);
        }
        inst.lia_constraints.push_back(std::move(lc));
    }

    auto res = northstar::auflia::solve_and_certify_auflia("cabi_auflia", "CABI", inst);
    if (out_certified) *out_certified = res.certified ? 1 : 0;

    if (res.status == northstar::auflia::AufliaStatus::SAT) {
        if (out_term_vals && static_cast<int>(res.sat_model.term_int_val.size()) == num_terms) {
            for (int i = 0; i < num_terms; ++i) {
                out_term_vals[i] = res.sat_model.term_int_val[static_cast<std::size_t>(i)];
            }
        }
        return NS_STATUS_SAT;
    }

    if (res.status == northstar::auflia::AufliaStatus::UNSAT) {
        if (out_proof_nodes) *out_proof_nodes = static_cast<uint64_t>(res.proof_nodes);
        if (out_mccarthy_steps) *out_mccarthy_steps = static_cast<uint64_t>(res.mccarthy_steps_checked);
        if (out_farkas_leaves) *out_farkas_leaves = static_cast<uint64_t>(res.lia_farkas_leaves_checked);
        return NS_STATUS_UNSAT;
    }

    return NS_STATUS_UNKNOWN;
}

int ns_verify_fp_kernel_range(int kernel_id,
                              int mode,
                              int split_depth,
                              int num_threads,
                              double* out_lo,
                              double* out_hi,
                              double* out_interval_width,
                              int* out_certified,
                              uint64_t* out_leaves,
                              uint64_t* out_samples) {
    if (out_certified) *out_certified = 0;
    if (out_leaves) *out_leaves = 0;
    if (out_samples) *out_samples = 0;

    auto suite = northstar::fp_range::build_fp_benchmark_suite();
    if (kernel_id < 0 || kernel_id >= static_cast<int>(suite.size()) ||
        (mode != 0 && mode != 1) || split_depth < 0 || split_depth > 14 || num_threads < 1) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& bench = suite[static_cast<std::size_t>(kernel_id)];
    auto iv_ref = northstar::fp_range::analyze_and_certify_fp(
        bench.expr, bench.root_box, northstar::oracle::FpBoundMode::INTERVAL, 0, 1);
    auto bm = (mode == 0) ? northstar::oracle::FpBoundMode::INTERVAL
                          : northstar::oracle::FpBoundMode::AFFINE;
    auto res = northstar::fp_range::analyze_and_certify_fp(
        bench.expr, bench.root_box, bm, split_depth, num_threads);

    if (out_lo) *out_lo = res.lo;
    if (out_hi) *out_hi = res.hi;
    if (out_interval_width) *out_interval_width = iv_ref.width;
    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_leaves) *out_leaves = static_cast<uint64_t>(res.leaf_count);
    if (out_samples) *out_samples = static_cast<uint64_t>(res.samples_checked);

    return (res.ok && res.certified) ? NS_STATUS_UNSAT : NS_STATUS_UNKNOWN;
}

int ns_verify_nn_crown_bench(int bench_id,
                             int max_bnb_leaves,
                             int num_threads,
                             double* out_ibp_width,
                             double* out_crown_width,
                             double* out_bnb_lo,
                             double* out_tightening_ratio,
                             int* out_certified,
                             uint64_t* out_leaves,
                             uint64_t* out_samples) {
    if (out_certified) *out_certified = 0;
    if (out_leaves) *out_leaves = 0;
    if (out_samples) *out_samples = 0;

    auto suite = northstar::nn_verify::build_nn_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size()) ||
        max_bnb_leaves < 1 || num_threads < 1) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::nn_verify::verify_nn_robustness(
        b.name, b.domain, b.net, b.spec, max_bnb_leaves, num_threads);

    if (out_ibp_width) *out_ibp_width = res.ibp_width;
    if (out_crown_width) *out_crown_width = res.crown_width;
    if (out_bnb_lo) *out_bnb_lo = res.bnb_lo;
    if (out_tightening_ratio) *out_tightening_ratio = res.bnb_tightening_ratio;
    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_leaves) *out_leaves = res.bnb_leaves;
    if (out_samples) *out_samples = res.samples_checked;

    if (res.status == northstar::nn_verify::NnStatus::SAFE) return NS_STATUS_UNSAT;
    if (res.status == northstar::nn_verify::NnStatus::UNSAFE) return NS_STATUS_SAT;
    return NS_STATUS_UNKNOWN;
}

int ns_verify_timed_automaton_bench(int bench_id,
                                    int* out_certified,
                                    uint64_t* out_invariant_zones,
                                    uint64_t* out_transitions_checked,
                                    uint64_t* out_trace_len,
                                    double* out_counterexample_time) {
    if (out_certified) *out_certified = 0;
    if (out_invariant_zones) *out_invariant_zones = 0;
    if (out_transitions_checked) *out_transitions_checked = 0;
    if (out_trace_len) *out_trace_len = 0;
    if (out_counterexample_time) *out_counterexample_time = 0.0;

    auto suite = northstar::timed_verify::build_timed_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size())) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::timed_verify::verify_timed_automaton(b.name, b.domain, b.time_unit, b.ta);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_invariant_zones) *out_invariant_zones = res.invariant_zones;
    if (out_transitions_checked) *out_transitions_checked = res.transitions_checked;
    if (out_trace_len) *out_trace_len = res.trace_length;
    if (out_counterexample_time) *out_counterexample_time = res.counterexample_time;

    if (res.status == northstar::timed_verify::TimedStatus::SAFE) return NS_STATUS_UNSAT;
    if (res.status == northstar::timed_verify::TimedStatus::UNSAFE) return NS_STATUS_SAT;
    return NS_STATUS_UNKNOWN;
}

int ns_verify_timed_fischer(int64_t bound_a,
                            int64_t bound_b,
                            int* out_certified,
                            uint64_t* out_invariant_zones,
                            uint64_t* out_transitions_checked,
                            uint64_t* out_trace_len,
                            double* out_counterexample_time) {
    if (out_certified) *out_certified = 0;
    if (out_invariant_zones) *out_invariant_zones = 0;
    if (out_transitions_checked) *out_transitions_checked = 0;
    if (out_trace_len) *out_trace_len = 0;
    if (out_counterexample_time) *out_counterexample_time = 0.0;

    if (bound_a < 1 || bound_b < 1 || bound_a > 10000 || bound_b > 10000) {
        return NS_STATUS_UNKNOWN;
    }

    auto ta = northstar::timed_verify::detail::make_fischer_ta(bound_a, bound_b);
    auto res = northstar::timed_verify::verify_timed_automaton("cabi_fischer", "RealTime/OS", "ms", ta);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_invariant_zones) *out_invariant_zones = res.invariant_zones;
    if (out_transitions_checked) *out_transitions_checked = res.transitions_checked;
    if (out_trace_len) *out_trace_len = res.trace_length;
    if (out_counterexample_time) *out_counterexample_time = res.counterexample_time;

    if (res.status == northstar::timed_verify::TimedStatus::SAFE) return NS_STATUS_UNSAT;
    if (res.status == northstar::timed_verify::TimedStatus::UNSAFE) return NS_STATUS_SAT;
    return NS_STATUS_UNKNOWN;
}

int ns_verify_sos_lyapunov_bench(int bench_id,
                                 int* out_certified,
                                 double* out_min_cholesky_pivot,
                                 double* out_max_identity_err,
                                 double* out_unstable_lambda) {
    if (out_certified) *out_certified = 0;
    if (out_min_cholesky_pivot) *out_min_cholesky_pivot = 0.0;
    if (out_max_identity_err) *out_max_identity_err = 0.0;
    if (out_unstable_lambda) *out_unstable_lambda = 0.0;

    auto suite = northstar::sos_verify::build_sos_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size())) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::sos_verify::verify_sos_benchmark(b);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_min_cholesky_pivot) *out_min_cholesky_pivot = res.min_cholesky_pivot;
    if (out_max_identity_err) *out_max_identity_err = res.max_poly_identity_err;
    if (out_unstable_lambda) *out_unstable_lambda = res.unstable_lambda;

    if (res.status == northstar::sos_verify::SosStatus::CERTIFIED_STABLE ||
        res.status == northstar::sos_verify::SosStatus::CERTIFIED_BARRIER) {
        return NS_STATUS_UNSAT;
    }
    if (res.status == northstar::sos_verify::SosStatus::UNSTABLE) {
        return NS_STATUS_SAT;
    }
    return NS_STATUS_UNKNOWN;
}

int ns_verify_dtmc_pctl_bench(int bench_id,
                              int* out_certified,
                              double* out_p_lo,
                              double* out_p_hi,
                              double* out_mttf_init,
                              double* out_max_linear_residual) {
    if (out_certified) *out_certified = 0;
    if (out_p_lo) *out_p_lo = 0.0;
    if (out_p_hi) *out_p_hi = 0.0;
    if (out_mttf_init) *out_mttf_init = 0.0;
    if (out_max_linear_residual) *out_max_linear_residual = 0.0;

    auto suite = northstar::dtmc_verify::build_dtmc_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size())) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::dtmc_verify::verify_dtmc_pctl(b.name, b.domain, b.time_unit, b.model);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_p_lo) *out_p_lo = res.p_lo;
    if (out_p_hi) *out_p_hi = res.p_hi;
    if (out_mttf_init) *out_mttf_init = res.mttf_init;
    if (out_max_linear_residual) {
        *out_max_linear_residual = std::max(res.reach_residual_inf, res.mttf_residual_inf);
    }

    if (!res.certified) return NS_STATUS_UNKNOWN;
    return (res.verdict == northstar::oracle::PctlVerdict::SATISFIED) ? NS_STATUS_UNSAT : NS_STATUS_SAT;
}

int ns_verify_ltl_buchi_bench(int bench_id,
                              int* out_certified,
                              uint64_t* out_product_states,
                              uint64_t* out_transitions_checked,
                              uint64_t* out_scc_count,
                              uint64_t* out_lasso_prefix_len,
                              uint64_t* out_lasso_cycle_len) {
    if (out_certified) *out_certified = 0;
    if (out_product_states) *out_product_states = 0;
    if (out_transitions_checked) *out_transitions_checked = 0;
    if (out_scc_count) *out_scc_count = 0;
    if (out_lasso_prefix_len) *out_lasso_prefix_len = 0;
    if (out_lasso_cycle_len) *out_lasso_cycle_len = 0;

    auto suite = northstar::ltl_verify::build_ltl_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size())) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::ltl_verify::verify_ltl_benchmark(b);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_product_states) *out_product_states = res.product_states_explored;
    if (out_transitions_checked) *out_transitions_checked = res.transitions_checked;
    if (out_scc_count) *out_scc_count = res.scc_count;
    if (out_lasso_prefix_len) *out_lasso_prefix_len = res.lasso_prefix_len;
    if (out_lasso_cycle_len) *out_lasso_cycle_len = res.lasso_cycle_len;

    if (!res.certified) return NS_STATUS_UNKNOWN;
    return (res.verdict == northstar::oracle::LtlVerdict::SATISFIED) ? NS_STATUS_UNSAT : NS_STATUS_SAT;
}

int ns_verify_hybrid_flowpipe_bench(int bench_id,
                                    int* out_certified,
                                    uint64_t* out_segments_checked,
                                    uint64_t* out_mode_switches,
                                    uint64_t* out_rk4_trajectories,
                                    uint64_t* out_rk4_unsound,
                                    double* out_bad_time) {
    if (out_certified) *out_certified = 0;
    if (out_segments_checked) *out_segments_checked = 0;
    if (out_mode_switches) *out_mode_switches = 0;
    if (out_rk4_trajectories) *out_rk4_trajectories = 0;
    if (out_rk4_unsound) *out_rk4_unsound = 0;
    if (out_bad_time) *out_bad_time = 0.0;

    auto suite = northstar::hybrid_verify::build_hybrid_benchmark_suite();
    if (bench_id < 0 || bench_id >= static_cast<int>(suite.size())) {
        return NS_STATUS_UNKNOWN;
    }

    const auto& b = suite[static_cast<std::size_t>(bench_id)];
    auto res = northstar::hybrid_verify::verify_hybrid_benchmark(b);

    if (out_certified) *out_certified = res.certified ? 1 : 0;
    if (out_segments_checked) *out_segments_checked = res.segments_checked;
    if (out_mode_switches) *out_mode_switches = res.mode_switches_checked;
    if (out_rk4_trajectories) *out_rk4_trajectories = res.rk4_trajectories_checked;
    if (out_rk4_unsound) *out_rk4_unsound = res.rk4_unsound_count;
    if (out_bad_time) *out_bad_time = res.bad_time;

    if (!res.certified) return NS_STATUS_UNKNOWN;
    return (res.status == northstar::oracle::HybridStatus::SAFE) ? NS_STATUS_UNSAT : NS_STATUS_SAT;
}

} // extern "C"

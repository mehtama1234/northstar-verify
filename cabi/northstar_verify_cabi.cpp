#include "northstar_verify_cabi.h"

#include "../oracle/drat_checker.hpp"
#include "../oracle/euf_lia_oracle.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/nra_kinduction_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v10_certified_lra_simplex.hpp"
#include "../solvers/v13_certified_nra_interval.hpp"
#include "../solvers/v14_kinduction_infinite.hpp"
#include "../solvers/v15_certified_euf.hpp"
#include "../solvers/v16_certified_lia_bnb.hpp"
#include "../solvers/v4_cdcl_inproc.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

extern "C" {

const char* ns_verify_version(void) {
    return "6.0.0";
}

int ns_verify_abi_version(void) {
    return 6;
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

} // extern "C"

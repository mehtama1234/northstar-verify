#pragma once

#include "../oracle/sat_oracle.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::solvers {

using northstar::oracle::CNF;
using northstar::oracle::RupProof;
using northstar::oracle::SolveStatus;

struct SolveResult {
    SolveStatus status = SolveStatus::UNKNOWN;
    std::vector<int> model;   // 1-indexed {0, 1}, populated if status == SAT
    RupProof rup_proof;       // populated if status == UNSAT
    uint64_t conflicts = 0;
    uint64_t decisions = 0;
    uint64_t propagations = 0;
    uint64_t restarts = 0;
    uint64_t learned_clauses = 0;
    double solve_ms = 0.0;
    int winning_worker = 0;   // populated by v3 portfolio
};

inline double elapsed_ms(std::chrono::steady_clock::time_point start) {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(now - start).count();
}

} // namespace northstar::solvers

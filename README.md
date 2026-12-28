# NorthStar-Verify v1.0.0

A 100% self-contained, zero-false-positive **CDCL SAT Solver + RUP Proof Checker + 4-Core OpenMP Parallel Portfolio Engine** built in C++20 under the **No Self-Grading Contract**.

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE.sha256`)*:
  - `verify_sat_model(cnf, model)`: independently checks that every single clause in the CNF is satisfied by the assignment.
  - `verify_rup_proof(cnf, rup_proof)`: independent **Reverse Unit Propagation (RUP)** UNSAT proof checker with its own 2-watched-literal BCP engine. Verifies every learned clause is implied by unit propagation from the original CNF + prior verified clauses, terminating in the empty clause `⊥`.
- **`oracle/test_oracle.cpp`**: Adversarial unit tests proving the oracle rejects invalid SAT models (1 unsatisfied clause, truncated models, invalid values) and forged/incomplete/shortcut RUP UNSAT proofs.
- **`benchmarks/cnf_suite.hpp`**: Standard hard CNF benchmark suite:
  - **Pigeonhole Principle**: `PHP-6`, `PHP-7`, `PHP-8` (UNSAT)
  - **N-Queens**: `N=12`, `N=16`, `N=20` (SAT)
  - **Graph 3-Coloring**: `3Col-Tripartite45` (SAT), `3Col-Mycielski4` & `3Col-Mycielski5` (UNSAT)
  - **Hardware Circuit Equivalence Miter**: `Miter-Adder-8bit`, `Miter-Adder-12bit` (Ripple-Carry Adder vs 4-bit-block Carry-Lookahead Adder XOR-miter — UNSAT)
  - **Random 3-SAT at Phase Transition (`m/n = 4.26`)**: `n = 80, 120, 150`
- **`solvers/`**:
  - `v0_dpll.hpp`: Recursive DPLL baseline with unit propagation and RUP proof emission.
  - `v1_cdcl_wl.hpp`: Non-chronological CDCL with 2-Watched Literals, 1-UIP conflict analysis, and RUP proof emission.
  - `v2_vsids_luby.hpp`: EVSIDS branching max-heap, Phase Saving, Luby Restarts, LBD (Glue) clause database management, local clause minimization, and RUP proof emission.
  - `v3_portfolio_omp.hpp`: 4-core OpenMP Parallel Portfolio CDCL racing 4 diversified workers (restart base, EVSIDS decay, polarity, clause retention, randomization) with atomic early-stop to the first verified SAT model or RUP UNSAT proof.
- **`scripts/bench_verify.cpp`**: Compiles with `-O3 -march=native -fopenmp -std=c++20 -Wall -Wextra -Werror`, runs all solvers on all 14 benchmarks, verifies 100% of SAT and UNSAT outputs against the frozen oracle, and emits `results/leaderboard_verify_4t.json` and SHA-256 signed `results/verify_receipt.json`.

## Running All Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```

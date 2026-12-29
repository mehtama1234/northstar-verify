# NorthStar-Verify v3.0.0

A 100% self-contained, zero-false-positive **CDCL SAT Solver + Independent DRAT Proof Checker + Certified Weighted Partial MaxSAT Engine + Certified Raft Distributed Consensus BMC + Certified `QF_BV` SMT-Lite & Bit-Hack Equivalence Suite + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v3.0.0

1. **Frozen v3 Oracle (`oracle/maxsat_oracle.hpp`, locked in `oracle/ORACLE_V3.sha256`):**
   - **Certified Weighted Partial MaxSAT Optimality Verifier:** independently verifies BOTH:
     1. *Upper-bound witness*: assignment satisfies 100% of hard clauses (via frozen v1 `sat_oracle.hpp`) and exact sum of falsified soft-clause weights equals `opt_cost`; AND
     2. *Lower-bound optimality certificate*: independently builds the canonical totalizer CNF for `Hard /\ (Cost <= opt_cost - 1)` and verifies the solver's DRAT UNSAT proof via frozen v2 `drat_checker.hpp`.
   - **Independent Raft Leader Election Trace Verifier:** standalone state-machine simulator verifying Election Safety (`at most 1 leader per term`) and verifying that any synthesized split-brain counterexample trace is a 100% legal transition sequence violating Election Safety.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`) and `oracle/drat_checker.hpp` (`ORACLE_V2.sha256`).
2. **Certified Weighted Partial MaxSAT Solver (`solvers/v7_certified_maxsat.hpp`):**
   - Iterative Totalizer-guided Weighted Partial MaxSAT solver backed by `v4_cdcl_inproc.hpp`.
   - Solves and certifies Minimum Vertex Cover (Petersen, Mycielski M4 / Grötzsch, Random `G(16)` & `G(18)`), Weighted Cloud VM Placement with Hard Affinity/Anti-Affinity/Capacity constraints, and Max-Cut (Petersen & Weighted 10-Node Network).
3. **Certified Distributed Consensus BMC (`solvers/v8_consensus_bmc.hpp`):**
   - Unrolls Raft-style Leader Election with network partitions and asymmetric message drops for `N = 3` and `N = 5` nodes up to `k = 10` steps.
   - Proves **Election Safety** (`never two distinct leaders in the same term`) for all reachable schedules `k = 1..10` under majority quorum (`Q = floor(N/2) + 1`) — **20/20 UNSAT + DRAT-certified**.
   - Weakens quorum by 1 (`Q = 2` on `N = 4`, `Q = 1` on `N = 3`) and synthesizes exact shortest **split-brain counterexample traces**, independently verified by the consensus simulator.
4. **Certified `QF_BV` Hardware & Compiler Bit-Hack Equivalence Suite (`solvers/v9_bithack_equiv.hpp`):**
   - Extended `v5_smt_bv.hpp` with `LSHR` and `ASHR` bit-blasting + independent BV AST evaluation.
   - Proves 16-bit & 32-bit branchless `abs(x)` (for `x != INT_MIN`), 16-bit SWAR parallel popcount vs naive popcount, 16-bit branchless `min(a,b)` & `max(a,b)`, and 16-bit barrel shifter vs shift-by-1 cascade (**6/6 UNSAT + DRAT-certified**).
   - Catches unguarded `abs(INT_MIN)` overflow with exact unique counterexample `x = 0x8000` (`-32768`, CNF + BV-eval verified).
5. **10-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`site/index.html`):**
   - Verifies all 3 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror` (0 warnings), runs v1 + v2 + v3 adversarial tests (including 16 new v3 tests in `tests/test_v3_maxsat_consensus.cpp`) under ASan + UBSan, runs v1 + v2 + v3 benchmarks, and validates all JSON receipts.

## Measured v3.0.0 Verification Results (`results/verify_v3_results.json`)

- **42 / 42 v3.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified Weighted Partial MaxSAT (`v7_certified_maxsat.hpp`)
- `MVC-Petersen-10v`: `opt_cost = 6` — **0.17 ms** solve, **0.11 ms** verify (10 LB-DRAT steps, `OPT+DRAT`)
- `MVC-Mycielski-M4-11v`: `opt_cost = 6` — **0.24 ms** solve, **0.12 ms** verify (10 LB-DRAT steps, `OPT+DRAT`)
- `MVC-Random-G16`: `opt_cost = 10` — **0.52 ms** solve, **0.25 ms** verify (26 LB-DRAT steps, `OPT+DRAT`)
- `MVC-Random-G18`: `opt_cost = 12` — **0.43 ms** solve, **0.33 ms** verify (42 LB-DRAT steps, `OPT+DRAT`)
- `Cloud-VM-Placement-6x3`: `opt_cost = 14` — **2.07 ms** solve, **0.77 ms** verify (13 LB-DRAT steps, `OPT+DRAT`)
- `MaxCut-Petersen-10v`: `opt_cost = 3` (Max-Cut = 12) — **1.28 ms** solve, **0.21 ms** verify (15 LB-DRAT steps, `OPT+DRAT`)
- `MaxCut-Weighted-10v`: `opt_cost = 4` — **8.09 ms** solve, **0.25 ms** verify (5 LB-DRAT steps, `OPT+DRAT`)

### Certified Raft Consensus BMC (`v8_consensus_bmc.hpp`)
- **Raft Safe (`N = 3, Q = 2, k = 1..10`)**: **10/10 UNSAT + DRAT-certified** (`k = 10`: 236.30 ms, 8,890 DRAT steps)
- **Raft Safe (`N = 5, Q = 3, k = 1..10`)**: **10/10 UNSAT + DRAT-certified** (`k = 10`: 6,134.19 ms, 87,905 DRAT steps)
- **Raft Buggy (`N = 4, Q = 2, k = 1..6`)**: `k = 1..5` UNSAT + DRAT; `k = 6` **SAT exact shortest split-brain** (Node 0 & Node 3 both LEADER in Term 1, 7.88 ms, sim-verified)
- **Raft Buggy (`N = 3, Q = 1, k = 1..2`)**: `k = 1` UNSAT + DRAT; `k = 2` **SAT exact shortest split-brain** (0.22 ms, sim-verified)

### Certified `QF_BV` Bit-Hack Equivalence (`v9_bithack_equiv.hpp`)
- `Branchless-Abs-16bit`: UNSAT — **402.68 ms** (42,565 DRAT steps, DRAT OK)
- `Branchless-Abs-32bit`: UNSAT — **720.50 ms** (41,562 DRAT steps, DRAT OK)
- `SWAR-Popcount-16bit`: UNSAT — **20.44 ms** (2,310 DRAT steps, DRAT OK)
- `Branchless-Min-16bit`: UNSAT — **0.98 ms** (145 DRAT steps, DRAT OK)
- `Branchless-Max-16bit`: UNSAT — **0.92 ms** (146 DRAT steps, DRAT OK)
- `Barrel-Shifter-vs-Cascade-16bit`: UNSAT — **8.70 ms** (386 DRAT steps, DRAT OK)
- `Buggy-Abs-INT_MIN-16bit`: SAT — **0.07 ms** (`x = 0x8000` / `-32768`, CNF + BV-eval OK)

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier (UB witness + DRAT LB proof) & Raft Leader Election Consensus Trace Verifier.
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, and `tests/test_v3_maxsat_consensus.cpp` (16 adversarial v3 tests).
- **`solvers/`**:
  - `v0_dpll.hpp` .. `v4_cdcl_inproc.hpp`: DPLL -> CDCL+WL -> VSIDS+Luby -> 4-Core OpenMP Portfolio -> CDCL Inprocessing + DRAT Vivification.
  - `v5_smt_bv.hpp`: Certified `QF_BV` Bit-Vector SMT-Lite engine (`ADD`, `SUB`, `MUL`, `MUL_CSA`, `AND`, `OR`, `XOR`, `SHL`, `LSHR`, `ASHR`, `EQ`, `ULT`, `SLT`, `ITE`).
  - `v6_bmc.hpp`: Certified Bounded Model Checking for 4-Track Railway Interlocking (`k = 1..16`).
  - `v7_certified_maxsat.hpp`: Certified Weighted Partial MaxSAT Solver (MVC, Cloud VM Placement, Max-Cut).
  - `v8_consensus_bmc.hpp`: Certified Raft Leader Election BMC & Split-Brain Synthesizer.
  - `v9_bithack_equiv.hpp`: Certified `QF_BV` Hardware & Compiler Bit-Hack Equivalence Suite.
- **`site/index.html`**: Zero-CDN interactive dashboard showcasing v1 + v2 + v3 with MaxSAT optimality tables, interactive Raft split-brain trace visualizer, Bit-Hack proofs, and Railway BMC trace visualizer.

## Running All 10 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```

# NorthStar-Verify v2.0.0

A 100% self-contained, zero-false-positive **CDCL SAT Solver + Independent DRAT Proof Checker + Certified Bit-Vector SMT-Lite Engine + Certified Bounded Model Checker** built in C++20 under the **No Self-Grading Contract**.

## What's New in v2.0.0

1. **Independent DRAT Proof Checker (`oracle/drat_checker.hpp`, locked in `oracle/ORACLE_V2.sha256`):**
   - Standalone zero-false-positive **DRAT** checker with 2-watched-literal BCP supporting **RUP** additions, **RAT** (Resolution Asymmetric Tautology) additions on explicit pivot `clause[0]`, and **`d` clause deletions**.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`oracle/ORACLE.sha256` untouched and verified).
2. **CDCL Inprocessing (`solvers/v4_cdcl_inproc.hpp`):**
   - **Clause Vivification**: strengthens learned/original clauses at decision level 0 by unit-propagating negated literals and dropping redundant literals, emitting DRAT `ADD(new)` + `DELETE(old)` steps.
   - **DRAT-Logged LBD Database Reduction**: emits `d` lines for every deleted learned clause so proof checking stays fast and 100% DRAT-certified.
3. **Certified Bit-Vector SMT-Lite Engine (`solvers/v5_smt_bv.hpp`):**
   - `QF_BV` AST + Tseitin / ripple-carry / carry-save bit-blaster supporting `ADD`, `SUB`, `MUL`, `MUL_CSA`, `AND`, `OR`, `XOR`, `SHL`, `EQ`, `ULT`, `SLT`, `ITE`.
   - Every **UNSAT** theorem is independently **DRAT-certified**; every **SAT** counterexample is independently verified by both CNF model verification and direct bit-vector AST evaluation.
4. **Certified Bounded Model Checking (`solvers/v6_bmc.hpp`):**
   - Unrolls a safety-critical **4-Track Railway Interlocking / Mutual-Exclusion Arbiter** for `k = 1..16` steps.
   - Proves safety (`no two conflicting tracks green simultaneously`, `no signal green while switch moving`) for all reachable states `k = 1..16` (16/16 UNSAT, DRAT-certified).
   - Injects a subtle watchdog wrap-around race condition at depth `k = 7`: proves `k = 1..6` safe (UNSAT, DRAT-certified) and synthesizes the exact shortest `k = 7` counterexample trace (verified by independent C++ state-machine simulation).
5. **ASan + UBSan Sanitizer Gate, GitHub Actions CI & Zero-CDN Dashboard:**
   - Full `-fsanitize=address,undefined -Wall -Wextra -Werror` gate in `scripts/run_all_gates.sh`.
   - CI workflow in `.github/workflows/ci.yml` and self-contained Zero-CDN interactive dashboard in `site/index.html`.

## Measured v2.0.0 Verification Results (`results/verify_v2_results.json`)

- **45 / 45 certified checks passed (0 failures, 100.0% pass rate)**
- **SMT-BV Formal Hardware & Software Theorems:**
  - `Adder-Comm-16bit` (`a + b == b + a`): UNSAT — **1.54 ms** (271 DRAT steps, DRAT OK)
  - `Adder-Comm-32bit` (`a + b == b + a`): UNSAT — **7.08 ms** (1,034 DRAT steps, DRAT OK)
  - `Adder-Assoc-16bit` (`(a + b) + c == a + (b + c)`): UNSAT — **25.93 ms** (4,910 DRAT steps, DRAT OK)
  - `Adder-Assoc-32bit` (`(a + b) + c == a + (b + c)`): UNSAT — **112.98 ms** (20,946 DRAT steps, DRAT OK)
  - `Mul-CSA-vs-ShiftAdd-8bit` (Carry-Save Array vs Shift-Add Multiplier): UNSAT — **353.27 ms** (26,884 DRAT steps, DRAT OK)
  - `Buggy-ALU-CarryFlip-16bit` (flipped carry bit 7): SAT counterexample (`a=0, b=0`) — **0.13 ms** (CNF + BV-eval OK)
  - `Signed-Overflow-Bug-16bit` (`a > 0 && b > 0 && a + b < 0`): SAT counterexample (`a=16384, b=16384`) — **0.11 ms** (CNF + BV-eval OK)
  - `Saturating-Adder-Safe-16bit` (patched saturating adder): UNSAT — **0.25 ms** (15 DRAT steps, DRAT OK)
- **4-Track Railway Interlocking BMC:**
  - Safe controller `k = 1..16`: **16/16 UNSAT + DRAT-certified** (`k = 16` solves in **4.65 ms**, DRAT verify **1.52 ms**)
  - Buggy controller: `k = 1..6` **6/6 UNSAT + DRAT-certified**, `k = 7` **SAT exact shortest counterexample** (`green=[1,0,1,0]` at `t=7`, simulation-verified in **0.01 ms**)

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen & SHA-256 locked in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/test_oracle.cpp`** & **`tests/test_drat_and_smt.cpp`**: Adversarial unit tests proving zero false positives across SAT, RUP, DRAT (corrupted RAT pivot, premature deletion, missing empty clause), SMT-BV, and Railway BMC.
- **`solvers/`**:
  - `v0_dpll.hpp`: Recursive DPLL baseline with RUP emission.
  - `v1_cdcl_wl.hpp`: Non-chronological CDCL with 2-Watched Literals and 1-UIP learning.
  - `v2_vsids_luby.hpp`: EVSIDS max-heap, Phase Saving, Luby Restarts, LBD management, clause minimization.
  - `v3_portfolio_omp.hpp`: 4-core OpenMP Parallel Portfolio CDCL.
  - `v4_cdcl_inproc.hpp`: CDCL with DRAT-certified Clause Vivification and DRAT-logged LBD database reduction.
  - `v5_smt_bv.hpp`: Certified Bit-Vector (`QF_BV`) SMT-Lite engine.
  - `v6_bmc.hpp`: Certified Bounded Model Checking engine for 4-Track Railway Interlocking.
- **`site/index.html`**: Zero-CDN interactive dashboard with measured v2.0.0 tables and interactive `k = 7` Railway counterexample trace visualizer.

## Running All 8 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```

#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

export OMP_WAIT_POLICY="${OMP_WAIT_POLICY:-PASSIVE}"

mkdir -p build lib results

echo "============================================================"
echo " NorthStar-Verify v10.0.0 — Full Verification & CI Gate Suite"
echo "============================================================"

echo "[Gate 1/26] Verifying frozen v1..v10 oracle SHA-256 locks..."
sha256sum -c oracle/ORACLE.sha256
sha256sum -c oracle/ORACLE_V2.sha256
sha256sum -c oracle/ORACLE_V3.sha256
sha256sum -c oracle/ORACLE_V4.sha256
sha256sum -c oracle/ORACLE_V5.sha256
sha256sum -c oracle/ORACLE_V6.sha256
sha256sum -c oracle/ORACLE_V7.sha256
sha256sum -c oracle/ORACLE_V8.sha256
sha256sum -c oracle/ORACLE_V9.sha256
sha256sum -c oracle/ORACLE_V10.sha256

echo "[Gate 2/26] Compiling and running v1 adversarial oracle unit tests (-Werror)..."
g++ -O3 -std=c++20 -Wall -Wextra -Werror oracle/test_oracle.cpp -o build/test_oracle
./build/test_oracle

echo "[Gate 3/26] ASan + UBSan Sanitizer Gate (v1..v10 adversarial test suites)..."
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    oracle/test_oracle.cpp -o build/test_oracle_asan
./build/test_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_drat_and_smt.cpp -o build/test_drat_and_smt_asan
./build/test_drat_and_smt_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_v3_maxsat_consensus.cpp -o build/test_v3_maxsat_consensus_asan
./build/test_v3_maxsat_consensus_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -pthread -std=c++20 -Wall -Wextra -Werror \
    tests/test_v4_farkas_drone.cpp -o build/test_v4_farkas_drone_asan
./build/test_v4_farkas_drone_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_v5_nra_kinduction.cpp -o build/test_v5_nra_kinduction_asan
./build/test_v5_nra_kinduction_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_v6_euf_lia.cpp -o build/test_v6_euf_lia_asan
./build/test_v6_euf_lia_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror \
    tests/test_v7_oracle.cpp -o build/test_v7_oracle_asan
./build/test_v7_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror \
    tests/test_v8_oracle.cpp -o build/test_v8_oracle_asan
./build/test_v8_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror \
    tests/test_v9_oracle.cpp -o build/test_v9_oracle_asan
./build/test_v9_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror \
    tests/test_v10_oracle.cpp -o build/test_v10_oracle_asan
./build/test_v10_oracle_asan

echo "[Gate 4/26] Building Unified C ABI v10 (lib/libnorthstar_verify.so) & running Python SDK v5..v10 E2E tests..."
g++ -O3 -march=native -frounding-math -fopenmp -fPIC -shared -std=c++20 -Wall -Wextra -Werror \
    cabi/northstar_verify_cabi.cpp -o lib/libnorthstar_verify.so
python3 tests/test_cabi_v5.py
python3 tests/test_cabi_v6.py
python3 tests/test_cabi_v7.py
python3 tests/test_cabi_v8.py
python3 tests/test_cabi_v9.py
python3 tests/test_cabi_v10.py

echo "[Gate 5/26] Compiling v1 4-core benchmark & RUP proof-check harness (0 warnings)..."
g++ -O3 -march=native -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify.cpp -o build/bench_verify

echo "[Gate 6/26] Running v1 4-thread benchmark (100% SAT-model & RUP-proof verified)..."
OMP_NUM_THREADS=4 ./build/bench_verify

echo "[Gate 7/26] Compiling & running v2.0.0 Inproc/DRAT + SMT-BV + BMC verification suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v2.cpp -o build/bench_verify_v2
./build/bench_verify_v2

echo "[Gate 8/26] Compiling & running v3.0.0 MaxSAT + Raft Consensus BMC + Bit-Hack suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v3.cpp -o build/bench_verify_v3
./build/bench_verify_v3

echo "[Gate 9/26] Compiling & running v4.0.0 Farkas LRA/LP + Drone CBF + 4-Core Parallel DRAT suite..."
g++ -O3 -march=native -pthread -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v4.cpp -o build/bench_verify_v4
./build/bench_verify_v4

echo "[Gate 10/26] Compiling & running v5.0.0 Certified QF_NRA + k-Induction Infinite-Horizon suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v5.cpp -o build/bench_verify_v5
./build/bench_verify_v5

echo "[Gate 11/26] Compiling & running v6.0.0 Certified QF_EUF + QF_LIA Branch-and-Bound suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v6.cpp -o build/bench_verify_v6
./build/bench_verify_v6

echo "[Gate 12/26] Compiling & running v7.0.0 Certified QF_AUFLIA + IEEE-754 FP64 Affine suite..."
g++ -O3 -march=native -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v7.cpp -o build/bench_verify_v7
./build/bench_verify_v7

echo "[Gate 13/26] Compiling & running v8.0.0 Certified NN CROWN+B&B + Timed-Automata DBM suite..."
g++ -O3 -march=native -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v8.cpp -o build/bench_verify_v8
./build/bench_verify_v8

echo "[Gate 14/26] Compiling & running v9.0.0 Certified SOS Lyapunov/CBF + DTMC PCTL/MTTF suite..."
g++ -O3 -march=native -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v9.cpp -o build/bench_verify_v9
./build/bench_verify_v9

echo "[Gate 15/26] Compiling & running v10.0.0 Certified LTL Buchi + Hybrid Flowpipe suite..."
g++ -O3 -march=native -frounding-math -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v10.cpp -o build/bench_verify_v10
./build/bench_verify_v10

echo "[Gate 16/26] Verifying v1 JSON schema & SHA-256 signed receipt..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/leaderboard_verify_4t.json", "r") as f:
    lb = json.load(f)
with open("results/verify_receipt.json", "r") as f:
    rc = json.load(f)

oracle_sha = sha256_file("oracle/sat_oracle.hpp")
lb_sha = sha256_file("results/leaderboard_verify_4t.json")

assert rc["oracle_sha256"] == oracle_sha, "oracle_sha256 mismatch!"
assert rc["leaderboard_sha256"] == lb_sha, "leaderboard_sha256 mismatch!"

payload = f"{oracle_sha}:{lb_sha}:{rc['sat_models_verified']}:{rc['rup_proofs_verified']}:{rc['verification_failures']}"
expected_sig = hashlib.sha256(payload.encode("utf-8")).hexdigest()
assert rc["receipt_sha256"] == expected_sig, "receipt_sha256 signature mismatch!"

assert rc["verification_failures"] == 0, "Non-zero verification failures!"
assert rc["sat_models_verified"] == rc["sat_models_total"] and rc["sat_models_total"] > 0
assert rc["rup_proofs_verified"] == rc["rup_proofs_total"] and rc["rup_proofs_total"] > 0
assert lb["oracle_summary"]["verification_failures"] == 0

for b in lb["benchmarks"]:
    for sname, srec in b["solvers"].items():
        assert srec["verified"] is True, f"Unverified run: {b['name']} / {sname}"

print(f"[PASS] v1 Receipt SHA-256 verified: {rc['receipt_sha256']}")
print(f"[PASS] v1 Oracle SHA-256 verified:  {oracle_sha}")
PY

echo "[Gate 17/26] Verifying v2.0.0 JSON schema, DRAT/BV/BMC certifications & dual-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v2_results.json", "r") as f:
    v2 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")

assert v2["version"] == "2.0.0", "Unexpected version!"
assert v2["oracle_v1_sha256"] == v1_sha, "oracle_v1_sha256 mismatch!"
assert v2["oracle_v2_sha256"] == v2_sha, "oracle_v2_sha256 mismatch!"
assert v2["summary"]["failed_checks"] == 0, "Non-zero v2 failures!"
assert v2["summary"]["passed_checks"] == v2["summary"]["total_checks"] == 45

for rec in v2["cdcl_v4_inproc"]:
    assert rec["certified"] is True, f"Uncertified v4 run: {rec['name']}"

for rec in v2["smt_bv_theorems"]:
    assert rec["certified"] is True, f"Uncertified SMT-BV theorem: {rec['name']}"

assert len(v2["bmc_railway_safe"]) == 16
for rec in v2["bmc_railway_safe"]:
    assert rec["status"] == "UNSAT" and rec["certified"] is True

assert len(v2["bmc_railway_buggy"]) == 7
for rec in v2["bmc_railway_buggy"][:6]:
    assert rec["status"] == "UNSAT" and rec["certified"] is True
bug7 = v2["bmc_railway_buggy"][6]
assert bug7["k"] == 7 and bug7["status"] == "SAT" and bug7["certified"] is True
assert len(bug7["trace"]) == 8 and bug7["trace"][-1]["safe"] is False

print(f"[PASS] v2 DRAT Oracle SHA-256 verified: {v2_sha}")
print(f"[PASS] v2.0.0 100% certified: {v2['summary']['passed_checks']}/{v2['summary']['total_checks']} checks, 0 failures.")
PY

echo "[Gate 18/26] Verifying v3.0.0 JSON schema, MaxSAT/Raft/Bit-Hack certifications & triple-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v3_results.json", "r") as f:
    v3 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")
v3_sha = sha256_file("oracle/maxsat_oracle.hpp")

assert v3["version"] == "3.0.0", "Unexpected v3 version!"
assert v3["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v3["gpu_measured"] is False, "gpu_measured must be false!"
assert v3["oracle_v1_sha256"] == v1_sha, "v3 oracle_v1_sha256 mismatch!"
assert v3["oracle_v2_sha256"] == v2_sha, "v3 oracle_v2_sha256 mismatch!"
assert v3["oracle_v3_sha256"] == v3_sha, "v3 oracle_v3_sha256 mismatch!"
assert v3["summary"]["failed_checks"] == 0, "Non-zero v3 failures!"
assert v3["summary"]["passed_checks"] == v3["summary"]["total_checks"] == 42

assert len(v3["certified_maxsat"]) == 7
for rec in v3["certified_maxsat"]:
    assert rec["certified"] is True, f"Uncertified MaxSAT: {rec['name']}"
    assert rec["lb_drat_steps"] > 0, f"Missing DRAT optimality proof: {rec['name']}"

assert len(v3["raft_safe_n3"]) == 10
for rec in v3["raft_safe_n3"]:
    assert rec["status"] == "UNSAT" and rec["certified"] is True

assert len(v3["raft_safe_n5"]) == 10
for rec in v3["raft_safe_n5"]:
    assert rec["status"] == "UNSAT" and rec["certified"] is True

assert len(v3["raft_buggy_n4"]) == 6
for rec in v3["raft_buggy_n4"][:5]:
    assert rec["status"] == "UNSAT" and rec["certified"] is True
sb4 = v3["raft_buggy_n4"][5]
assert sb4["k"] == 6 and sb4["status"] == "SAT" and sb4["certified"] is True
assert len(sb4["trace"]) == 7 and sb4["trace"][-1]["safe"] is False

assert len(v3["raft_buggy_n3"]) == 2
assert v3["raft_buggy_n3"][0]["status"] == "UNSAT" and v3["raft_buggy_n3"][0]["certified"] is True
sb3 = v3["raft_buggy_n3"][1]
assert sb3["k"] == 2 and sb3["status"] == "SAT" and sb3["certified"] is True
assert len(sb3["trace"]) == 3 and sb3["trace"][-1]["safe"] is False

assert len(v3["bithack_theorems"]) == 7
for rec in v3["bithack_theorems"]:
    assert rec["certified"] is True, f"Uncertified Bit-Hack: {rec['name']}"
bug_abs = [r for r in v3["bithack_theorems"] if r["name"] == "Buggy-Abs-INT_MIN-16bit"][0]
assert bug_abs["status"] == "SAT" and bug_abs["counterexample"]["x"] == 32768

print(f"[PASS] v3 MaxSAT+Consensus Oracle SHA-256 verified: {v3_sha}")
print(f"[PASS] v3.0.0 100% certified: {v3['summary']['passed_checks']}/{v3['summary']['total_checks']} checks, 0 failures.")
PY

echo "[Gate 19/26] Verifying v4.0.0 JSON schema, Farkas LRA/LP, Drone CBF, Parallel DRAT & quad-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v4_results.json", "r") as f:
    v4 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")
v3_sha = sha256_file("oracle/maxsat_oracle.hpp")
v4_sha = sha256_file("oracle/farkas_oracle.hpp")

assert v4["version"] == "4.0.0", "Unexpected v4 version!"
assert v4["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v4["gpu_measured"] is False, "gpu_measured must be false!"
assert v4["oracle_v1_sha256"] == v1_sha, "v4 oracle_v1_sha256 mismatch!"
assert v4["oracle_v2_sha256"] == v2_sha, "v4 oracle_v2_sha256 mismatch!"
assert v4["oracle_v3_sha256"] == v3_sha, "v4 oracle_v3_sha256 mismatch!"
assert v4["oracle_v4_sha256"] == v4_sha, "v4 oracle_v4_sha256 mismatch!"
assert v4["summary"]["failed_checks"] == 0, "Non-zero v4 failures!"
assert v4["summary"]["passed_checks"] == v4["summary"]["total_checks"] == 16

assert len(v4["certified_lra_lp"]) == 8
for rec in v4["certified_lra_lp"]:
    assert rec["certified"] is True, f"Uncertified LRA/LP: {rec['name']}"
    if rec["status"] == "UNSAT":
        assert rec["farkas_yTb"] < -1e-7 and rec["farkas_yTA_inf"] < 1e-9
    elif rec["status"] == "LP_OPTIMAL":
        assert rec["duality_gap"] < 1e-8 and rec["max_primal_violation"] < 1e-9
    elif rec["status"] == "SAT":
        assert rec["max_primal_violation"] < 1e-9

assert len(v4["drone_cbf_safety"]) == 4
for rec in v4["drone_cbf_safety"]:
    assert rec["certified"] is True, f"Uncertified Drone CBF: {rec['name']}"
    assert rec["physics_verified"] is True
    if rec["status"] == "UNSAT":
        assert rec["drat_steps"] > 0
    else:
        ce = rec["counterexample"]
        assert ce["breached_wall"] is True and ce["d_stop"] > ce["d_wall"]

assert len(v4["parallel_drat_portfolio"]) == 4
for rec in v4["parallel_drat_portfolio"]:
    assert rec["certified_1t"] is True and rec["certified_4t"] is True, f"Uncertified parallel run: {rec['name']}"
    if rec["status"] == "UNSAT":
        assert rec["drat_steps"] > 0

print(f"[PASS] v4 Farkas+Drone Oracle SHA-256 verified: {v4_sha}")
print(f"[PASS] v4.0.0 100% certified: {v4['summary']['passed_checks']}/{v4['summary']['total_checks']} checks, 0 failures (4-core DRAT geomean speedup = {v4['summary']['parallel_geomean_speedup']:.2f}x).")
PY

echo "[Gate 20/26] Verifying v5.0.0 JSON schema, QF_NRA, k-Induction Infinite-Horizon & penta-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v5_results.json", "r") as f:
    v5 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")
v3_sha = sha256_file("oracle/maxsat_oracle.hpp")
v4_sha = sha256_file("oracle/farkas_oracle.hpp")
v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp")

assert v5["version"] == "5.0.0", "Unexpected v5 version!"
assert v5["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v5["gpu_measured"] is False, "gpu_measured must be false!"
assert v5["oracle_v1_sha256"] == v1_sha, "v5 oracle_v1_sha256 mismatch!"
assert v5["oracle_v2_sha256"] == v2_sha, "v5 oracle_v2_sha256 mismatch!"
assert v5["oracle_v3_sha256"] == v3_sha, "v5 oracle_v3_sha256 mismatch!"
assert v5["oracle_v4_sha256"] == v4_sha, "v5 oracle_v4_sha256 mismatch!"
assert v5["oracle_v5_sha256"] == v5_sha, "v5 oracle_v5_sha256 mismatch!"
assert v5["summary"]["failed_checks"] == 0, "Non-zero v5 failures!"
assert v5["summary"]["passed_checks"] == v5["summary"]["total_checks"] == 9

assert len(v5["certified_nra"]) == 6
unsat_nra = [r for r in v5["certified_nra"] if r["status"] == "UNSAT"]
sat_nra = [r for r in v5["certified_nra"] if r["status"] == "SAT"]
assert len(unsat_nra) == 4 and len(sat_nra) == 2
for rec in unsat_nra:
    assert rec["certified"] is True and rec["leaf_count"] >= 1 and rec["max_leaf_sup"] < 0.0
for rec in sat_nra:
    assert rec["certified"] is True and rec["witness_inf"] > 0.0 and len(rec["witness"]) >= 2

assert len(v5["certified_kinduction"]) == 3
for rec in v5["certified_kinduction"]:
    assert rec["certified"] is True
    assert rec["base_unsat"] is True and rec["step_unsat"] is True
    assert rec["base_drat_steps"] > 0 and rec["step_drat_steps"] > 0

print(f"[PASS] v5 NRA+k-Induction Oracle SHA-256 verified: {v5_sha}")
print(f"[PASS] v5.0.0 100% certified: {v5['summary']['passed_checks']}/{v5['summary']['total_checks']} checks, 0 failures.")
PY

echo "[Gate 21/26] Verifying v6.0.0 JSON schema, QF_EUF, QF_LIA Branch-and-Bound & hexa-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v6_results.json", "r") as f:
    v6 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")
v3_sha = sha256_file("oracle/maxsat_oracle.hpp")
v4_sha = sha256_file("oracle/farkas_oracle.hpp")
v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp")
v6_sha = sha256_file("oracle/euf_lia_oracle.hpp")

assert v6["version"] == "6.0.0", "Unexpected v6 version!"
assert v6["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v6["gpu_measured"] is False, "gpu_measured must be false!"
assert v6["oracle_v1_sha256"] == v1_sha, "v6 oracle_v1_sha256 mismatch!"
assert v6["oracle_v2_sha256"] == v2_sha, "v6 oracle_v2_sha256 mismatch!"
assert v6["oracle_v3_sha256"] == v3_sha, "v6 oracle_v3_sha256 mismatch!"
assert v6["oracle_v4_sha256"] == v4_sha, "v6 oracle_v4_sha256 mismatch!"
assert v6["oracle_v5_sha256"] == v5_sha, "v6 oracle_v5_sha256 mismatch!"
assert v6["oracle_v6_sha256"] == v6_sha, "v6 oracle_v6_sha256 mismatch!"
assert v6["summary"]["failed_checks"] == 0, "Non-zero v6 failures!"
assert v6["summary"]["passed_checks"] == v6["summary"]["total_checks"] == 12

assert len(v6["certified_euf"]) == 6
unsat_euf = [r for r in v6["certified_euf"] if r["status"] == "UNSAT"]
sat_euf = [r for r in v6["certified_euf"] if r["status"] == "SAT"]
assert len(unsat_euf) == 4 and len(sat_euf) == 2
for rec in unsat_euf:
    assert rec["certified"] is True and rec["proof_steps"] > 0
for rec in sat_euf:
    assert rec["certified"] is True and rec["num_classes"] > 0

assert len(v6["certified_lia"]) == 6
sat_lia = [r for r in v6["certified_lia"] if r["status"] == "SAT"]
unsat_lia = [r for r in v6["certified_lia"] if r["status"] == "UNSAT"]
assert len(sat_lia) == 3 and len(unsat_lia) == 3
for rec in sat_lia:
    assert rec["certified"] is True and rec["max_integrality_err"] < 1e-12
    assert rec["max_primal_violation"] < 1e-9 and len(rec["integer_x"]) == rec["num_vars"]
for rec in unsat_lia:
    assert rec["certified"] is True and rec["root_lp_feasible"] is True
    assert rec["leaf_count"] >= 2 and rec["internal_count"] >= 1
    assert rec["worst_yTA_inf"] < 1e-9 and rec["max_yTb"] < -1e-7

print(f"[PASS] v6 EUF+LIA Oracle SHA-256 verified: {v6_sha}")
print(f"[PASS] v6.0.0 100% certified: {v6['summary']['passed_checks']}/{v6['summary']['total_checks']} checks, 0 failures.")
PY

echo "[Gate 22/26] Verifying v7.0.0 JSON schema, QF_AUFLIA, FP64 Directed-Rounding Affine & hepta-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v7_benchmarks.json", "r") as f:
    v7 = json.load(f)

v1_sha = sha256_file("oracle/sat_oracle.hpp")
v2_sha = sha256_file("oracle/drat_checker.hpp")
v3_sha = sha256_file("oracle/maxsat_oracle.hpp")
v4_sha = sha256_file("oracle/farkas_oracle.hpp")
v5_sha = sha256_file("oracle/nra_kinduction_oracle.hpp")
v6_sha = sha256_file("oracle/euf_lia_oracle.hpp")
v7_sha = sha256_file("oracle/auflia_fp_oracle.hpp")

assert v7["version"] == "7.0.0", "Unexpected v7 version!"
assert v7["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v7["gpu_measured"] is False, "gpu_measured must be false!"
assert v7["oracle_v1_sha256"] == v1_sha, "v7 oracle_v1_sha256 mismatch!"
assert v7["oracle_v2_sha256"] == v2_sha, "v7 oracle_v2_sha256 mismatch!"
assert v7["oracle_v3_sha256"] == v3_sha, "v7 oracle_v3_sha256 mismatch!"
assert v7["oracle_v4_sha256"] == v4_sha, "v7 oracle_v4_sha256 mismatch!"
assert v7["oracle_v5_sha256"] == v5_sha, "v7 oracle_v5_sha256 mismatch!"
assert v7["oracle_v6_sha256"] == v6_sha, "v7 oracle_v6_sha256 mismatch!"
assert v7["oracle_v7_sha256"] == v7_sha, "v7 oracle_v7_sha256 mismatch!"
assert v7["summary"]["failed_checks"] == 0, "Non-zero v7 failures!"
assert v7["summary"]["passed_checks"] == v7["summary"]["total_checks"] == 13
assert v7["summary"]["geomean_affine_tightening"] >= 2.0

assert len(v7["certified_auflia"]) == 7
unsat_a = [r for r in v7["certified_auflia"] if r["status"] == "UNSAT"]
sat_a = [r for r in v7["certified_auflia"] if r["status"] == "SAT"]
assert len(unsat_a) == 5 and len(sat_a) == 2
for rec in unsat_a:
    assert rec["certified"] is True and rec["proof_nodes"] >= 1 and rec["mccarthy_steps_checked"] >= 1
for rec in sat_a:
    assert rec["certified"] is True

assert len(v7["certified_fp_range"]) == 6
for rec in v7["certified_fp_range"]:
    assert rec["certified"] is True
    assert rec["affine_tightening_ratio"] >= 2.0
    assert rec["samples_checked"] >= 2048

print(f"[PASS] v7 AUFLIA+FP64 Oracle SHA-256 verified: {v7_sha}")
print(f"[PASS] v7.0.0 100% certified: {v7['summary']['passed_checks']}/{v7['summary']['total_checks']} checks, 0 failures (Affine geomean = {v7['summary']['geomean_affine_tightening']:.2f}x, B&B = {v7['summary']['geomean_bnb_tightening']:.2f}x, 4T OMP = {v7['summary']['geomean_omp_4t_speedup']:.2f}x).")
PY

echo "[Gate 23/26] Verifying v8.0.0 JSON schema, NN CROWN+B&B, Timed-Automata DBM & octa-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v8_benchmarks.json", "r") as f:
    v8 = json.load(f)

for idx, path in enumerate([
    "oracle/sat_oracle.hpp",
    "oracle/drat_checker.hpp",
    "oracle/maxsat_oracle.hpp",
    "oracle/farkas_oracle.hpp",
    "oracle/nra_kinduction_oracle.hpp",
    "oracle/euf_lia_oracle.hpp",
    "oracle/auflia_fp_oracle.hpp",
    "oracle/nn_timed_oracle.hpp",
], start=1):
    assert v8[f"oracle_v{idx}_sha256"] == sha256_file(path), f"v8 oracle_v{idx}_sha256 mismatch!"

assert v8["version"] == "8.0.0", "Unexpected v8 version!"
assert v8["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v8["gpu_measured"] is False, "gpu_measured must be false!"
assert v8["summary"]["failed_checks"] == 0, "Non-zero v8 failures!"
assert v8["summary"]["passed_checks"] == v8["summary"]["total_checks"] == 13
assert v8["summary"]["geomean_crown_tightening"] >= 3.0

assert len(v8["certified_nn_crown"]) == 7
safe_nn = [r for r in v8["certified_nn_crown"] if r["status"] == "SAFE"]
unsafe_nn = [r for r in v8["certified_nn_crown"] if r["status"] == "UNSAFE"]
assert len(safe_nn) == 6 and len(unsafe_nn) == 1
for rec in safe_nn:
    assert rec["certified"] is True and rec["samples_checked"] >= 2048 and rec["bnb_lo"] >= 0.0
for rec in unsafe_nn:
    assert rec["certified"] is True

assert len(v8["certified_timed_automata"]) == 6
safe_ta = [r for r in v8["certified_timed_automata"] if r["status"] == "SAFE"]
unsafe_ta = [r for r in v8["certified_timed_automata"] if r["status"] == "UNSAFE"]
assert len(safe_ta) == 4 and len(unsafe_ta) == 2
for rec in safe_ta:
    assert rec["certified"] is True and rec["invariant_zones"] >= 1 and rec["transitions_checked"] >= 1
for rec in unsafe_ta:
    assert rec["certified"] is True and rec["trace_length"] >= 1

print(f"[PASS] v8 NN+Timed Oracle SHA-256 verified: {v8['oracle_v8_sha256']}")
print(f"[PASS] v8.0.0 100% certified: {v8['summary']['passed_checks']}/{v8['summary']['total_checks']} checks, 0 failures (CROWN geomean = {v8['summary']['geomean_crown_tightening']:.2f}x, B&B = {v8['summary']['geomean_bnb_tightening']:.2f}x).")
PY

echo "[Gate 24/26] Verifying v9.0.0 JSON schema, SOS Lyapunov/CBF, DTMC PCTL/MTTF & nona-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v9_benchmarks.json", "r") as f:
    v9 = json.load(f)

for idx, path in enumerate([
    "oracle/sat_oracle.hpp",
    "oracle/drat_checker.hpp",
    "oracle/maxsat_oracle.hpp",
    "oracle/farkas_oracle.hpp",
    "oracle/nra_kinduction_oracle.hpp",
    "oracle/euf_lia_oracle.hpp",
    "oracle/auflia_fp_oracle.hpp",
    "oracle/nn_timed_oracle.hpp",
    "oracle/sos_pctl_oracle.hpp",
], start=1):
    assert v9[f"oracle_v{idx}_sha256"] == sha256_file(path), f"v9 oracle_v{idx}_sha256 mismatch!"

assert v9["version"] == "9.0.0", "Unexpected v9 version!"
assert v9["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v9["gpu_measured"] is False, "gpu_measured must be false!"
assert v9["summary"]["failed_checks"] == 0, "Non-zero v9 failures!"
assert v9["summary"]["passed_checks"] == v9["summary"]["total_checks"] == 14
assert v9["summary"]["min_sos_cholesky_pivot"] > 0.0
assert v9["summary"]["max_sos_identity_err"] < 1e-12
assert v9["summary"]["max_dtmc_linear_residual"] < 1e-12

assert len(v9["certified_sos_lyapunov"]) == 7
for rec in v9["certified_sos_lyapunov"]:
    assert rec["certified"] is True and rec["max_poly_identity_err"] < 1e-12
    if rec["status"] != "UNSTABLE":
        assert rec["min_cholesky_pivot"] > 0.0

assert len(v9["certified_dtmc_pctl"]) == 6
sat_dtmc = [r for r in v9["certified_dtmc_pctl"] if r["verdict"] == "SATISFIED"]
viol_dtmc = [r for r in v9["certified_dtmc_pctl"] if r["verdict"] == "VIOLATED"]
assert len(sat_dtmc) == 5 and len(viol_dtmc) == 1
for rec in v9["certified_dtmc_pctl"]:
    assert rec["certified"] is True
    assert rec["max_row_sum_err"] < 1e-13
    assert rec["reach_residual_inf"] < 1e-12 and rec["mttf_residual_inf"] < 1e-12

campus = [r for r in v9["certified_dtmc_pctl"] if r["name"] == "DTMC-AI-Campus-100MW-N11-FiveNines"][0]
assert campus["verdict"] == "SATISFIED" and campus["availability_pct"] >= 99.999

sw = v9["omp_reliability_sweep"]
assert sw["total_curves"] == 64 and sw["certified_curves"] == 64

print(f"[PASS] v9 SOS+PCTL Oracle SHA-256 verified: {v9['oracle_v9_sha256']}")
print(f"[PASS] v9.0.0 100% certified: {v9['summary']['passed_checks']}/{v9['summary']['total_checks']} checks, 0 failures (SOS min_piv = {v9['summary']['min_sos_cholesky_pivot']:.4f}, max_id_err = {v9['summary']['max_sos_identity_err']:.2e}, OMP sweep = 64/64).")
PY

echo "[Gate 25/26] Verifying v10.0.0 JSON schema, LTL Buchi, Hybrid Flowpipe & deca-oracle SHA-256..."
python3 - <<'PY'
import hashlib, json

def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()

with open("results/verify_v10_benchmarks.json", "r") as f:
    v10 = json.load(f)

for idx, path in enumerate([
    "oracle/sat_oracle.hpp",
    "oracle/drat_checker.hpp",
    "oracle/maxsat_oracle.hpp",
    "oracle/farkas_oracle.hpp",
    "oracle/nra_kinduction_oracle.hpp",
    "oracle/euf_lia_oracle.hpp",
    "oracle/auflia_fp_oracle.hpp",
    "oracle/nn_timed_oracle.hpp",
    "oracle/sos_pctl_oracle.hpp",
    "oracle/ltl_hybrid_oracle.hpp",
], start=1):
    assert v10[f"oracle_v{idx}_sha256"] == sha256_file(path), f"v10 oracle_v{idx}_sha256 mismatch!"

assert v10["version"] == "10.0.0", "Unexpected v10 version!"
assert v10["measured_on_silicon"] is True, "measured_on_silicon must be true!"
assert v10["gpu_measured"] is False, "gpu_measured must be false!"
assert v10["summary"]["failed_checks"] == 0, "Non-zero v10 failures!"
assert v10["summary"]["passed_checks"] == v10["summary"]["total_checks"] == 13
assert v10["summary"]["total_rk4_unsound_count"] == 0
assert v10["summary"]["omp_refinement_speedup_4t"] >= 1.5

assert len(v10["certified_ltl_buchi"]) == 6
sat_ltl = [r for r in v10["certified_ltl_buchi"] if r["verdict"] == "SATISFIED"]
viol_ltl = [r for r in v10["certified_ltl_buchi"] if r["verdict"] == "VIOLATED"]
assert len(sat_ltl) == 4 and len(viol_ltl) == 2
for rec in sat_ltl:
    assert rec["certified"] is True and rec["scc_count"] > 0 and rec["product_states"] > 0
for rec in viol_ltl:
    assert rec["certified"] is True and rec["lasso_cycle_len"] >= 1

assert len(v10["certified_hybrid_flowpipe"]) == 6
safe_hyb = [r for r in v10["certified_hybrid_flowpipe"] if r["status"] == "SAFE"]
unsafe_hyb = [r for r in v10["certified_hybrid_flowpipe"] if r["status"] == "UNSAFE"]
assert len(safe_hyb) == 4 and len(unsafe_hyb) == 2
for rec in safe_hyb:
    assert rec["certified"] is True and rec["segments_checked"] > 0
    assert rec["rk4_trajectories_checked"] >= 1024 and rec["rk4_unsound_count"] == 0
for rec in unsafe_hyb:
    assert rec["certified"] is True and rec["bad_time"] > 0.0 and rec["mode_switches_checked"] >= 1

omp = v10["omp_hybrid_refinement"]
assert omp["total_boxes"] == 64 and omp["certified_boxes"] == 64
assert omp["combined_grid_certified"] is True and omp["speedup_4t"] >= 1.5

print(f"[PASS] v10 LTL+Hybrid Oracle SHA-256 verified: {v10['oracle_v10_sha256']}")
print(f"[PASS] v10.0.0 100% certified: {v10['summary']['passed_checks']}/{v10['summary']['total_checks']} checks, 0 failures (OMP 64-box = {omp['speedup_4t']:.2f}x, RK4 unsound = 0).")
PY

echo "[Gate 26/26] Rebuilding Zero-CDN dashboard (site/index.html)..."
python3 scripts/build_dashboard.py

echo "============================================================"
echo " ALL 26 GATES PASSED — NorthStar-Verify v10.0.0 VERIFIED!"
echo "============================================================"

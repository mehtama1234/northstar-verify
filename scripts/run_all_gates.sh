#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

mkdir -p build results

echo "============================================================"
echo " NorthStar-Verify v3.0.0 — Full Verification & CI Gate Suite"
echo "============================================================"

echo "[Gate 1/10] Verifying frozen v1, v2 & v3 oracle SHA-256 locks..."
sha256sum -c oracle/ORACLE.sha256
sha256sum -c oracle/ORACLE_V2.sha256
sha256sum -c oracle/ORACLE_V3.sha256

echo "[Gate 2/10] Compiling and running v1 adversarial oracle unit tests (-Werror)..."
g++ -O3 -std=c++20 -Wall -Wextra -Werror oracle/test_oracle.cpp -o build/test_oracle
./build/test_oracle

echo "[Gate 3/10] ASan + UBSan Sanitizer Gate (v1 oracle + v2 DRAT/SMT/BMC + v3 MaxSAT/Consensus/BitHack)..."
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    oracle/test_oracle.cpp -o build/test_oracle_asan
./build/test_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_drat_and_smt.cpp -o build/test_drat_and_smt_asan
./build/test_drat_and_smt_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_v3_maxsat_consensus.cpp -o build/test_v3_maxsat_consensus_asan
./build/test_v3_maxsat_consensus_asan

echo "[Gate 4/10] Compiling v1 4-core benchmark & RUP proof-check harness (0 warnings)..."
g++ -O3 -march=native -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify.cpp -o build/bench_verify

echo "[Gate 5/10] Running v1 4-thread benchmark (100% SAT-model & RUP-proof verified)..."
OMP_NUM_THREADS=4 ./build/bench_verify

echo "[Gate 6/10] Compiling & running v2.0.0 Inproc/DRAT + SMT-BV + BMC verification suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v2.cpp -o build/bench_verify_v2
./build/bench_verify_v2

echo "[Gate 7/10] Compiling & running v3.0.0 MaxSAT + Raft Consensus BMC + Bit-Hack suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v3.cpp -o build/bench_verify_v3
./build/bench_verify_v3

echo "[Gate 8/10] Verifying v1 JSON schema & SHA-256 signed receipt..."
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

echo "[Gate 9/10] Verifying v2.0.0 JSON schema, DRAT/BV/BMC certifications & dual-oracle SHA-256..."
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

echo "[Gate 10/10] Verifying v3.0.0 JSON schema, MaxSAT/Raft/Bit-Hack certifications & triple-oracle SHA-256..."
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

echo "============================================================"
echo " ALL 10 GATES PASSED — NorthStar-Verify v3.0.0 VERIFIED!"
echo "============================================================"

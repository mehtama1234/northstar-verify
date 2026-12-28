#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

mkdir -p build results

echo "============================================================"
echo " NorthStar-Verify v2.0.0 — Full Verification & CI Gate Suite"
echo "============================================================"

echo "[Gate 1/8] Verifying frozen v1 & v2 oracle SHA-256 locks..."
sha256sum -c oracle/ORACLE.sha256
sha256sum -c oracle/ORACLE_V2.sha256

echo "[Gate 2/8] Compiling and running v1 adversarial oracle unit tests (-Werror)..."
g++ -O3 -std=c++20 -Wall -Wextra -Werror oracle/test_oracle.cpp -o build/test_oracle
./build/test_oracle

echo "[Gate 3/8] ASan + UBSan Sanitizer Gate (v1 oracle + v2 DRAT/Inproc/SMT-BV/BMC)..."
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    oracle/test_oracle.cpp -o build/test_oracle_asan
./build/test_oracle_asan
g++ -O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++20 -Wall -Wextra -Werror \
    tests/test_drat_and_smt.cpp -o build/test_drat_and_smt_asan
./build/test_drat_and_smt_asan

echo "[Gate 4/8] Compiling v1 4-core benchmark & RUP proof-check harness (0 warnings)..."
g++ -O3 -march=native -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify.cpp -o build/bench_verify

echo "[Gate 5/8] Running v1 4-thread benchmark (100% SAT-model & RUP-proof verified)..."
OMP_NUM_THREADS=4 ./build/bench_verify

echo "[Gate 6/8] Compiling & running v2.0.0 Inproc/DRAT + SMT-BV + BMC verification suite..."
g++ -O3 -march=native -std=c++20 -Wall -Wextra -Werror scripts/bench_verify_v2.cpp -o build/bench_verify_v2
./build/bench_verify_v2

echo "[Gate 7/8] Verifying v1 JSON schema & SHA-256 signed receipt..."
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

echo "[Gate 8/8] Verifying v2.0.0 JSON schema, DRAT/BV/BMC certifications & dual-oracle SHA-256..."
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

echo "============================================================"
echo " ALL 8 GATES PASSED — NorthStar-Verify v2.0.0 VERIFIED!"
echo "============================================================"

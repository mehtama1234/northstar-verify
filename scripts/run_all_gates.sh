#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

mkdir -p build results

echo "============================================================"
echo " NorthStar-Verify v1.0.0 — Full Verification & CI Gate Suite"
echo "============================================================"

echo "[Gate 1/5] Verifying frozen oracle SHA-256 (oracle/ORACLE.sha256)..."
sha256sum -c oracle/ORACLE.sha256

echo "[Gate 2/5] Compiling and running adversarial oracle unit tests..."
g++ -O3 -std=c++20 -Wall -Wextra -Werror oracle/test_oracle.cpp -o build/test_oracle
./build/test_oracle

echo "[Gate 3/5] Compiling benchmark & proof-check harness (0 warnings)..."
g++ -O3 -march=native -fopenmp -std=c++20 -Wall -Wextra -Werror scripts/bench_verify.cpp -o build/bench_verify

echo "[Gate 4/5] Running 4-thread benchmark with 100% SAT-model & RUP-proof verification..."
OMP_NUM_THREADS=4 ./build/bench_verify

echo "[Gate 5/5] Independently verifying JSON schema & SHA-256 signed receipt..."
python3 - <<'PY'
import hashlib, json, sys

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

print(f"[PASS] Receipt SHA-256 verified: {rc['receipt_sha256']}")
print(f"[PASS] Oracle SHA-256 verified:  {oracle_sha}")
print(f"[PASS] 100% verified: {rc['sat_models_verified']}/{rc['sat_models_total']} SAT models, "
      f"{rc['rup_proofs_verified']}/{rc['rup_proofs_total']} RUP UNSAT proofs, 0 failures.")
PY

echo "============================================================"
echo " ALL 5 GATES PASSED — NorthStar-Verify v1.0.0 VERIFIED!"
echo "============================================================"

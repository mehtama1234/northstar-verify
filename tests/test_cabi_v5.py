#!/usr/bin/env python3
"""End-to-end verification tests for libnorthstar_verify.so C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import NorthStarVerify


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI checks (backwards-compatible with ABI >= 5)
    ver = ns.version()
    abi = ns.abi_version()
    major = int(ver.split(".")[0]) if ver else 0
    assert major >= 5, f"Expected version >= 5.0.0, got {ver!r}"
    assert abi >= 5, f"Expected ABI version >= 5, got {abi}"
    print(f"  [PASS] C ABI version={ver}, abi={abi}")

    # 2. SAT CNF (satisfiable)
    sat_res = ns.solve_sat_cnf(3, [[1, 2], [-1, 3], [-2, -3], [1, 3]])
    assert sat_res["status"] == "SAT" and sat_res["certified"] is True
    assert sat_res["model"] is not None and len(sat_res["model"]) == 3
    print(f"  [PASS] C ABI SAT CNF verified: model={sat_res['model']}")

    # 3. UNSAT CNF (DRAT-certified)
    unsat_res = ns.solve_sat_cnf(2, [[1, 2], [-1, 2], [1, -2], [-1, -2]])
    assert unsat_res["status"] == "UNSAT" and unsat_res["certified"] is True
    assert unsat_res["drat_steps"] > 0
    print(f"  [PASS] C ABI UNSAT CNF DRAT-certified: steps={unsat_res['drat_steps']}")

    # 4. QF_LRA Feasible (SAT)
    lra_sat = ns.solve_lra_feasibility(
        A=[[1.0, 1.0], [-1.0, 0.0], [0.0, -1.0]],
        b=[5.0, -1.0, -1.0],
    )
    assert lra_sat["status"] == "SAT" and lra_sat["certified"] is True
    assert lra_sat["x"] is not None
    print(f"  [PASS] C ABI LRA SAT certified: x={lra_sat['x']}")

    # 5. QF_LRA Infeasible (UNSAT + Farkas proof)
    lra_unsat = ns.solve_lra_feasibility(
        A=[[1.0, 1.0], [-1.0, -1.0]],
        b=[2.0, -5.0],
    )
    assert lra_unsat["status"] == "UNSAT" and lra_unsat["certified"] is True
    assert lra_unsat["farkas_y"] is not None
    print(f"  [PASS] C ABI LRA UNSAT Farkas-certified: y={lra_unsat['farkas_y']}")

    # 6. QF_NRA Lyapunov Safe (UNSAT subpaving)
    nra_safe = ns.verify_nra_lyapunov_safe((0.4, 1.2), (-0.5, 0.5))
    assert nra_safe["status"] == "UNSAT" and nra_safe["certified"] is True
    assert nra_safe["leaf_count"] >= 1 and nra_safe["max_sup"] < 0.0
    print(
        f"  [PASS] C ABI NRA Lyapunov UNSAT certified: leaves={nra_safe['leaf_count']}, "
        f"max_sup={nra_safe['max_sup']:.6f}"
    )

    # 7. QF_NRA Lyapunov Unsafe (SAT counterexample)
    nra_unsafe = ns.verify_nra_lyapunov_safe((0.4, 3.0), (-0.5, 0.5))
    assert nra_unsafe["status"] == "SAT" and nra_unsafe["certified"] is True
    assert nra_unsafe["witness"] is not None
    print(f"  [PASS] C ABI NRA Lyapunov SAT counterexample certified: x*={nra_unsafe['witness']}")

    # 8. Railway k-Induction Infinite-Horizon Safety (Base DRAT + Step DRAT)
    kind_res = ns.verify_railway_kinduction(k=2)
    assert kind_res["status"] == "UNSAT" and kind_res["certified"] is True
    assert kind_res["base_drat_steps"] > 0 and kind_res["step_drat_steps"] > 0
    print(
        f"  [PASS] C ABI Railway k-Induction (k={kind_res['k']}) infinite-horizon DRAT-certified: "
        f"base_steps={kind_res['base_drat_steps']}, step_steps={kind_res['step_drat_steps']}"
    )

    print("All 8 C ABI + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

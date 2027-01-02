#!/usr/bin/env python3
"""End-to-end verification tests for NorthStar-Verify v9.0.0 C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import NorthStarVerify


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI checks (backwards-compatible with ABI >= 9)
    ver = ns.version()
    abi = ns.abi_version()
    major = int(ver.split(".")[0]) if ver else 0
    assert major >= 9, f"Expected version >= 9.0.0, got {ver!r}"
    assert abi >= 9, f"Expected ABI version >= 9, got {abi}"
    print(f"  [PASS] C ABI v9+ version={ver}, abi={abi}")

    # 2. v21 SOS Cubic Damped Oscillator (Global Lyapunov certified)
    osc = ns.verify_sos_lyapunov_bench(bench_id=0)
    assert osc["status"] == "SAFE" and osc["certified"] is True
    assert osc["min_cholesky_pivot"] > 0.5 and osc["max_identity_err"] < 1e-12
    print(
        f"  [PASS] C ABI v9 SOS Cubic Oscillator SAFE certified: "
        f"min_piv={osc['min_cholesky_pivot']:.4f}, id_err={osc['max_identity_err']:.2e}"
    )

    # 3. v21 SOS Van der Pol Reversed-Time ROA + Aerospace Pitch-Rate Barrier
    vdp = ns.verify_sos_lyapunov_bench(bench_id=2)
    cbf = ns.verify_sos_lyapunov_bench(bench_id=4)
    assert vdp["status"] == "SAFE" and vdp["certified"] is True and vdp["min_cholesky_pivot"] > 0.0
    assert cbf["status"] == "SAFE" and cbf["certified"] is True and cbf["min_cholesky_pivot"] > 0.0
    print(
        f"  [PASS] C ABI v9 SOS VanDerPol ROA (piv={vdp['min_cholesky_pivot']:.4f}) & "
        f"Aerospace CBF (piv={cbf['min_cholesky_pivot']:.4f}) certified"
    )

    # 4. v21 Intentionally Unstable Polynomial System cleanly rejected via Jacobian eigenpair
    unst = ns.verify_sos_lyapunov_bench(bench_id=6)
    assert unst["status"] == "UNSTABLE" and unst["certified"] is True
    assert unst["unstable_lambda"] > 0.5 and unst["max_identity_err"] < 1e-12
    print(
        f"  [PASS] C ABI v9 SOS Unstable system cleanly rejected: "
        f"lambda={unst['unstable_lambda']:.4f}"
    )

    # 5. v22 100 MW AI Campus N-1-1 Power/Cooling Backup (>= 99.999% Five-Nines certified!)
    campus = ns.verify_dtmc_pctl_bench(bench_id=1)
    assert campus["verdict"] == "SATISFIED" and campus["certified"] is True
    assert campus["availability_pct"] >= 99.999 and campus["p_hi"] <= 1e-5
    assert campus["max_linear_residual"] < 1e-12
    print(
        f"  [PASS] C ABI v9 DTMC 100MW AI Campus N-1-1 Five-Nines certified: "
        f"avail={campus['availability_pct']:.5f}%, P_hi={campus['p_hi']:.3e}, res={campus['max_linear_residual']:.2e}"
    )

    # 6. v22 Under-Provisioned N+0 SPOF AI Campus cleanly fails 99.999% SLA + QEC survival SATISFIED
    spof = ns.verify_dtmc_pctl_bench(bench_id=5)
    qec = ns.verify_dtmc_pctl_bench(bench_id=2)
    assert spof["verdict"] == "VIOLATED" and spof["certified"] is True and spof["p_lo"] > 1e-5
    assert qec["verdict"] == "SATISFIED" and qec["certified"] is True and qec["mttf_init"] > 500.0
    print(
        f"  [PASS] C ABI v9 DTMC N+0 SPOF VIOLATED (avail={spof['availability_pct']:.2f}%) & "
        f"QEC Survival SATISFIED (MTTF={qec['mttf_init']:.1f} cycles)"
    )

    # 7. Backwards-compat spot check on v8 NN CROWN & v8 Timed Fischer
    acas = ns.verify_nn_crown_bench(bench_id=0, max_bnb_leaves=64, num_threads=4)
    assert acas["status"] == "SAFE" and acas["certified"] is True
    print(f"  [PASS] C ABI v9 backwards-compat v8 NN CROWN check passed: tightening={acas['tightening_ratio']:.2f}x")

    print("All 7 C ABI v9 + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

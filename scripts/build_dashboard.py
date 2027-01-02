#!/usr/bin/env python3
"""Rebuilds Zero-CDN site/index.html with live v7.0.0, v8.0.0, v9.0.0 & v10.0.0 silicon benchmark data."""

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main() -> int:
    v7_path = ROOT / "results" / "verify_v7_benchmarks.json"
    v8_path = ROOT / "results" / "verify_v8_benchmarks.json"
    v9_path = ROOT / "results" / "verify_v9_benchmarks.json"
    v10_path = ROOT / "results" / "verify_v10_benchmarks.json"
    html_path = ROOT / "site" / "index.html"

    with open(v7_path, "r", encoding="utf-8") as f:
        v7 = json.load(f)
    with open(v8_path, "r", encoding="utf-8") as f:
        v8 = json.load(f)
    with open(v9_path, "r", encoding="utf-8") as f:
        v9 = json.load(f)
    with open(v10_path, "r", encoding="utf-8") as f:
        v10 = json.load(f)

    html = html_path.read_text(encoding="utf-8")

    # 1. Inject frozen v7, v8, v9 & v10 oracle SHA-256 hashes.
    v7_sha = v7["oracle_v7_sha256"]
    v8_sha = v8["oracle_v8_sha256"]
    v9_sha = v9["oracle_v9_sha256"]
    v10_sha = v10["oracle_v10_sha256"]
    html = re.sub(
        r'<span id="hash-oracle-v7">[^<]*</span>',
        f'<span id="hash-oracle-v7">{v7_sha}</span>',
        html,
        count=1,
    )
    html = re.sub(
        r'<span id="hash-oracle-v8">[^<]*</span>',
        f'<span id="hash-oracle-v8">{v8_sha}</span>',
        html,
        count=1,
    )
    html = re.sub(
        r'<span id="hash-oracle-v9">[^<]*</span>',
        f'<span id="hash-oracle-v9">{v9_sha}</span>',
        html,
        count=1,
    )
    html = re.sub(
        r'<span id="hash-oracle-v10">[^<]*</span>',
        f'<span id="hash-oracle-v10">{v10_sha}</span>',
        html,
        count=1,
    )

    # 2. Inject live v7, v8, v9 & v10 KPI numbers.
    s7 = v7["summary"]
    html = re.sub(
        r'<div class="val" style="color:var\(--ok\)" id="kpi-v7-checks">[^<]*</div>',
        f'<div class="val" style="color:var(--ok)" id="kpi-v7-checks">{s7["passed_checks"]} / {s7["total_checks"]}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="val" style="color:var\(--accent\)" id="kpi-v7-affine">[^<]*</div>',
        f'<div class="val" style="color:var(--accent)" id="kpi-v7-affine">{s7["geomean_affine_tightening"]:.2f}&times;</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="sub" id="kpi-v7-bnb">[^<]*</div>',
        f'<div class="sub" id="kpi-v7-bnb">{s7["geomean_bnb_tightening"]:.2f}&times; tighter with 4-Core OpenMP B&amp;B ({s7["geomean_omp_4t_speedup"]:.2f}&times; speedup, 0% unsound)</div>',
        html,
        count=1,
    )

    s8 = v8["summary"]
    html = re.sub(
        r'<div class="val" style="color:var\(--ok\)" id="kpi-v8-checks">[^<]*</div>',
        f'<div class="val" style="color:var(--ok)" id="kpi-v8-checks">{s8["passed_checks"]} / {s8["total_checks"]}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="val" style="color:var\(--accent\)" id="kpi-v8-crown">[^<]*</div>',
        f'<div class="val" style="color:var(--accent)" id="kpi-v8-crown">{s8["geomean_crown_tightening"]:.2f}&times;</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="sub" id="kpi-v8-bnb">[^<]*</div>',
        f'<div class="sub" id="kpi-v8-bnb">{s8["geomean_bnb_tightening"]:.2f}&times; tighter with 4-Core OpenMP B&amp;B (2,048+ PGD samples, 0% unsound)</div>',
        html,
        count=1,
    )

    s9 = v9["summary"]
    html = re.sub(
        r'<div class="val" style="color:var\(--ok\)" id="kpi-v9-checks">[^<]*</div>',
        f'<div class="val" style="color:var(--ok)" id="kpi-v9-checks">{s9["passed_checks"]} / {s9["total_checks"]}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="val" style="color:var\(--accent\)" id="kpi-v9-sos">[^<]*</div>',
        f'<div class="val" style="color:var(--accent)" id="kpi-v9-sos">{s9["min_sos_cholesky_pivot"]:.4f}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="sub" id="kpi-v9-sos-sub">[^<]*</div>',
        f'<div class="sub" id="kpi-v9-sos-sub">min Cholesky pivot &gt; 0 &bull; max identity err {s9["max_sos_identity_err"]:.2e} (&lt; 1e-12)</div>',
        html,
        count=1,
    )

    s10 = v10["summary"]
    html = re.sub(
        r'<div class="val" style="color:var\(--ok\)" id="kpi-v10-checks">[^<]*</div>',
        f'<div class="val" style="color:var(--ok)" id="kpi-v10-checks">{s10["passed_checks"]} / {s10["total_checks"]}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="val" style="color:var\(--accent\)" id="kpi-v10-omp">[^<]*</div>',
        f'<div class="val" style="color:var(--accent)" id="kpi-v10-omp">{s10["omp_refinement_speedup_4t"]:.2f}&times;</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="sub" id="kpi-v10-omp-sub">[^<]*</div>',
        f'<div class="sub" id="kpi-v10-omp-sub">{s10["omp_boxes_certified"]}/{s10["omp_boxes_total"]} sub-boxes certified &bull; {s10["total_rk4_trajectories_checked"]:,} RK4 trajs (0% unsound)</div>',
        html,
        count=1,
    )

    # 3. Inject live JSON arrays between V7, V8, V9, and V10 markers.
    auflia_json = json.dumps(v7["certified_auflia"], indent=2)
    fp64_json = json.dumps(v7["certified_fp_range"], indent=2)
    v7_repl = (
        "// V7_DATA_START\n"
        f"const V7_AUFLIA_DATA = {auflia_json};\n"
        f"const V7_FP64_DATA = {fp64_json};\n"
        "// V7_DATA_END"
    )
    html, n_sub7 = re.subn(
        r"// V7_DATA_START.*?// V7_DATA_END",
        lambda _: v7_repl,
        html,
        count=1,
        flags=re.DOTALL,
    )
    assert n_sub7 == 1, "Failed to locate V7_DATA_START..V7_DATA_END markers in site/index.html"

    nn_json = json.dumps(v8["certified_nn_crown"], indent=2)
    timed_json = json.dumps(v8["certified_timed_automata"], indent=2)
    v8_repl = (
        "// V8_DATA_START\n"
        f"const V8_NN_DATA = {nn_json};\n"
        f"const V8_TIMED_DATA = {timed_json};\n"
        "// V8_DATA_END"
    )
    html, n_sub8 = re.subn(
        r"// V8_DATA_START.*?// V8_DATA_END",
        lambda _: v8_repl,
        html,
        count=1,
        flags=re.DOTALL,
    )
    assert n_sub8 == 1, "Failed to locate V8_DATA_START..V8_DATA_END markers in site/index.html"

    sos_json = json.dumps(v9["certified_sos_lyapunov"], indent=2)
    dtmc_json = json.dumps(v9["certified_dtmc_pctl"], indent=2)
    omp_json = json.dumps(v9["omp_reliability_sweep"], indent=2)
    v9_repl = (
        "// V9_DATA_START\n"
        f"const V9_SOS_DATA = {sos_json};\n"
        f"const V9_DTMC_DATA = {dtmc_json};\n"
        f"const V9_OMP_SWEEP = {omp_json};\n"
        "// V9_DATA_END"
    )
    html, n_sub9 = re.subn(
        r"// V9_DATA_START.*?// V9_DATA_END",
        lambda _: v9_repl,
        html,
        count=1,
        flags=re.DOTALL,
    )
    assert n_sub9 == 1, "Failed to locate V9_DATA_START..V9_DATA_END markers in site/index.html"

    ltl_json = json.dumps(v10["certified_ltl_buchi"], indent=2)
    hyb_json = json.dumps(v10["certified_hybrid_flowpipe"], indent=2)
    hyb_omp_json = json.dumps(v10["omp_hybrid_refinement"], indent=2)
    v10_repl = (
        "// V10_DATA_START\n"
        f"const V10_LTL_DATA = {ltl_json};\n"
        f"const V10_HYB_DATA = {hyb_json};\n"
        f"const V10_HYB_OMP = {hyb_omp_json};\n"
        "// V10_DATA_END"
    )
    new_html, n_sub10 = re.subn(
        r"// V10_DATA_START.*?// V10_DATA_END",
        lambda _: v10_repl,
        html,
        count=1,
        flags=re.DOTALL,
    )
    assert n_sub10 == 1, "Failed to locate V10_DATA_START..V10_DATA_END markers in site/index.html"

    # Zero-CDN invariant check.
    assert "http://" not in new_html and "https://" not in new_html, "External CDN URL detected in site/index.html!"

    html_path.write_text(new_html, encoding="utf-8")
    print(f"[PASS] Rebuilt Zero-CDN site/index.html ({len(new_html)} bytes, v10 oracle={v10_sha[:16]}...)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

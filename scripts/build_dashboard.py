#!/usr/bin/env python3
"""Rebuilds Zero-CDN site/index.html with live v7.0.0 silicon benchmark data."""

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main() -> int:
    v7_path = ROOT / "results" / "verify_v7_benchmarks.json"
    html_path = ROOT / "site" / "index.html"

    with open(v7_path, "r", encoding="utf-8") as f:
        v7 = json.load(f)

    html = html_path.read_text(encoding="utf-8")

    # 1. Inject frozen v7 oracle SHA-256 hash.
    v7_sha = v7["oracle_v7_sha256"]
    html = re.sub(
        r'<span id="hash-oracle-v7">[^<]*</span>',
        f'<span id="hash-oracle-v7">{v7_sha}</span>',
        html,
        count=1,
    )

    # 2. Inject live KPI numbers.
    s = v7["summary"]
    html = re.sub(
        r'<div class="val" style="color:var\(--ok\)" id="kpi-v7-checks">[^<]*</div>',
        f'<div class="val" style="color:var(--ok)" id="kpi-v7-checks">{s["passed_checks"]} / {s["total_checks"]}</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="val" style="color:var\(--accent\)" id="kpi-v7-affine">[^<]*</div>',
        f'<div class="val" style="color:var(--accent)" id="kpi-v7-affine">{s["geomean_affine_tightening"]:.2f}&times;</div>',
        html,
        count=1,
    )
    html = re.sub(
        r'<div class="sub" id="kpi-v7-bnb">[^<]*</div>',
        f'<div class="sub" id="kpi-v7-bnb">{s["geomean_bnb_tightening"]:.2f}&times; tighter with 4-Core OpenMP B&amp;B ({s["geomean_omp_4t_speedup"]:.2f}&times; speedup, 0% unsound)</div>',
        html,
        count=1,
    )

    # 3. Inject live JSON arrays between // V7_DATA_START and // V7_DATA_END.
    auflia_json = json.dumps(v7["certified_auflia"], indent=2)
    fp64_json = json.dumps(v7["certified_fp_range"], indent=2)
    replacement = (
        "// V7_DATA_START\n"
        f"const V7_AUFLIA_DATA = {auflia_json};\n"
        f"const V7_FP64_DATA = {fp64_json};\n"
        "// V7_DATA_END"
    )
    new_html, n_sub = re.subn(
        r"// V7_DATA_START.*?// V7_DATA_END",
        lambda _: replacement,
        html,
        count=1,
        flags=re.DOTALL,
    )
    assert n_sub == 1, "Failed to locate V7_DATA_START..V7_DATA_END markers in site/index.html"

    # Zero-CDN invariant check.
    assert "http://" not in new_html and "https://" not in new_html, "External CDN URL detected in site/index.html!"

    html_path.write_text(new_html, encoding="utf-8")
    print(f"[PASS] Rebuilt Zero-CDN site/index.html ({len(new_html)} bytes, v7 oracle={v7_sha[:16]}...)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

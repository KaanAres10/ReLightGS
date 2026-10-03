"""
sweep_summary.py: score a brightness sweep on the held-out val split and pick one value.

Usage (called by run_exposure_sweep.ps1):
  python evaluation/sweep_summary.py --root evaluation_sweep/hdr --param exposure

Expects <root>/v_<value>/<scene>/relight/<env>/r_*.png rendered from transforms_val.json.
Scores every (value, scene, env) with evaluate.py's GS-IR-protocol metrics against
datasets/TensoIR/<scene>/val_NNN/rgba_<env>.png, writes
<root>/v_<value>/<scene>/metrics_relight_<env>.json, and prints mean PSNR/SSIM/LPIPS per value.

Selection rule (fixed before running): the value with the highest mean val PSNR over all
scenes x envs. SSIM and LPIPS are reported but not used for selection.
The choice is written to <root>/sweep_summary.json.
"""

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from evaluate import eval_relight  # noqa: E402

ENVMAPS = ["bridge", "city", "fireplace", "forest", "night"]
SCENES = ["lego", "armadillo", "ficus", "hotdog"]


def main():
    ap = argparse.ArgumentParser(description="Score a val-split brightness sweep")
    ap.add_argument("--root", required=True, type=Path, help="Sweep root holding v_<value>/ dirs")
    ap.add_argument("--param", default="exposure", help="Name of the swept preset key (for the report)")
    ap.add_argument("--gt-root", default=Path("datasets/TensoIR"), type=Path)
    args = ap.parse_args()

    value_dirs = sorted((d for d in args.root.glob("v_*") if d.is_dir()),
                        key=lambda d: float(d.name[2:]))
    if not value_dirs:
        sys.exit(f"No v_<value> directories under {args.root}")

    rows = []
    for vd in value_dirs:
        value = float(vd.name[2:])
        per = []
        for scene in SCENES:
            for env in ENVMAPS:
                renders = vd / scene / "relight" / env
                if not renders.is_dir():
                    print(f"  missing {renders}")
                    continue
                out = vd / scene / f"metrics_relight_{env}.json"
                if out.exists():
                    m = json.loads(out.read_text())
                else:
                    m = eval_relight(renders, args.gt_root / scene, env, split="val")
                    out.write_text(json.dumps(m, indent=2))
                per.append(m)
        n = len(per)
        mean = lambda k: sum(m[k] for m in per) / n if n else float("nan")
        rows.append({"value": value, "n_pairs": n, "PSNR": mean("PSNR"),
                     "SSIM": mean("SSIM"), "LPIPS": mean("LPIPS")})

    expected = len(SCENES) * len(ENVMAPS)
    complete = [r for r in rows if r["n_pairs"] == expected]
    best = max(complete, key=lambda r: r["PSNR"]) if complete else None

    print(f"\n  Val-split sweep of '{args.param}'  ({args.root})")
    print(f"  {'value':>7}  {'pairs':>5}  {'PSNR':>7}  {'SSIM':>7}  {'LPIPS':>7}")
    for r in rows:
        mark = "  <- selected (max mean val PSNR)" if best is r else ""
        print(f"  {r['value']:7.3f}  {r['n_pairs']:5d}  {r['PSNR']:7.3f}  {r['SSIM']:7.4f}  {r['LPIPS']:7.4f}{mark}")
    if best is not None:
        edge = best is complete[0] or best is complete[-1]
        if edge and len(complete) > 1:
            print("  WARNING: best value is at the edge of the swept range; extend the range and rerun.")
        (args.root / "sweep_summary.json").write_text(json.dumps(
            {"param": args.param, "split": "val", "rule": "max mean val PSNR",
             "selected": best["value"], "at_range_edge": bool(edge and len(complete) > 1),
             "rows": rows}, indent=2))


if __name__ == "__main__":
    main()

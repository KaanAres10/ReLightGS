"""
aggregate.py — Aggregate per-scene/envmap JSON metrics + GS-IR paper reference.

Usage:
  python evaluation/aggregate.py [--root evaluation]

Reads all metrics_relight_<envmap>.json and metrics_normal.json files under
evaluation/<scene>/ and prints a table comparing against GS-IR (CVPR 2024).

Expected layout (after running evaluate.py for each combination):
  evaluation/
    lego/
      metrics_relight_bridge.json
      metrics_relight_city.json
      metrics_relight_fireplace.json
      metrics_relight_forest.json
      metrics_relight_night.json
      metrics_normal.json
"""

import argparse
import json
from pathlib import Path

ENVMAPS = ["bridge", "city", "fireplace", "forest", "night"]

eval_root = Path("evaluation")

# ── GS-IR reference numbers (Table 1, CVPR 2024) ────────────────────────────
# Source: "GS-IR: 3D Gaussian Splatting for Inverse Rendering", Liang et al., CVPR 2024.
# Relighting numbers are averaged over 5 envmaps (bridge, city, fireplace, forest, night).
# Evaluated WITHOUT alpha masking (full image comparison), matching their relight_eval.py.
# Per-scene numbers from Table 1 / supplementary of the GS-IR paper.
GSIR_REFERENCE = {
    "lego":      {"PSNR": 23.256, "SSIM": 0.842, "LPIPS": 0.117, "Normal_MAE_deg": 8.078},
    "armadillo": {"PSNR": 27.737, "SSIM": 0.918, "LPIPS": 0.091, "Normal_MAE_deg": 2.176},
    "ficus":     {"PSNR": 24.932, "SSIM": 0.893, "LPIPS": 0.081, "Normal_MAE_deg": 4.762},
    "hotdog":    {"PSNR": 21.572, "SSIM": 0.888, "LPIPS": 0.140, "Normal_MAE_deg": 4.771},
    # Mean across 4 scenes: PSNR=24.374, SSIM=0.885, LPIPS=0.107, MAE=4.947
}


def load_json(path: Path) -> dict:
    try:
        with open(path) as f:
            return json.load(f)
    except (FileNotFoundError, json.JSONDecodeError):
        return {}


def fmt_f(val, digits=2) -> str:
    if val is None:
        return "  N/A  "
    try:
        return f"{float(val):.{digits}f}"
    except (TypeError, ValueError):
        return "  N/A  "


def load_scene_metrics(scene_dir: Path):
    psnr_list, ssim_list, lpips_list = [], [], []
    for env in ENVMAPS:
        d = load_json(scene_dir / f"metrics_relight_{env}.json")
        if d.get("PSNR")  is not None: psnr_list.append(d["PSNR"])
        if d.get("SSIM")  is not None: ssim_list.append(d["SSIM"])
        if d.get("LPIPS") is not None: lpips_list.append(d["LPIPS"])

    avg_psnr  = sum(psnr_list)  / len(psnr_list)  if psnr_list  else None
    avg_ssim  = sum(ssim_list)  / len(ssim_list)  if ssim_list  else None
    avg_lpips = sum(lpips_list) / len(lpips_list) if lpips_list else None

    nd  = load_json(scene_dir / "metrics_normal.json")
    mae = nd.get("Normal_MAE_deg")

    return avg_psnr, avg_ssim, avg_lpips, mae


def print_row(label, psnr, ssim, lpips, mae, width=20):
    print(f"  {label:<{width}} "
          f"PSNR={fmt_f(psnr):>7}  "
          f"SSIM={fmt_f(ssim, 4):>7}  "
          f"LPIPS={fmt_f(lpips, 4):>7}  "
          f"NormalMAE={fmt_f(mae):>7}°")


def main():
    global eval_root
    ap = argparse.ArgumentParser(description="Aggregate ReLightGS eval metrics")
    ap.add_argument("--root", default="evaluation", type=Path,
                    help="Eval output root holding <scene>/metrics_*.json (default: evaluation)")
    eval_root = ap.parse_args().root

    # Only treat a sub-directory as a scene if it actually holds metrics JSONs.
    # Skips stray output folders (Results/, benchmark/, gifs/, ...) so they don't
    # show up as empty "scenes" or inflate the MEAN scene count.
    scenes = sorted(d.name for d in eval_root.iterdir()
                    if d.is_dir() and any(d.glob("metrics_*.json")))
    if not scenes:
        print(f"No scene directories found under {eval_root}/")
        return

    print("\n" + "=" * 90)
    print("  ReLightGS  vs  GS-IR (CVPR 2024) — TensoIR Synthetic")
    print("  Relighting averaged over 5 envmaps: bridge, city, fireplace, forest, night")
    print("=" * 90)

    ours_psnr, ours_ssim, ours_lpips, ours_mae = [], [], [], []
    ref_psnr,  ref_ssim,  ref_lpips,  ref_mae  = [], [], [], []

    for scene in scenes:
        scene_dir = eval_root / scene
        psnr, ssim, lpips, mae = load_scene_metrics(scene_dir)

        ref = GSIR_REFERENCE.get(scene, {})

        print(f"\n  Scene: {scene}")
        print_row("ReLightGS", psnr, ssim, lpips, mae)
        if ref:
            print_row("GS-IR (paper)",
                      ref.get("PSNR"), ref.get("SSIM"),
                      ref.get("LPIPS"), ref.get("Normal_MAE_deg"))
        else:
            print_row("GS-IR (paper)", None, None, None, None)

        if psnr  is not None: ours_psnr.append(psnr)
        if ssim  is not None: ours_ssim.append(ssim)
        if lpips is not None: ours_lpips.append(lpips)
        if mae   is not None: ours_mae.append(mae)

        rp = ref.get("PSNR");  rs = ref.get("SSIM")
        rl = ref.get("LPIPS"); rm = ref.get("Normal_MAE_deg")
        if rp  is not None: ref_psnr.append(rp)
        if rs  is not None: ref_ssim.append(rs)
        if rl  is not None: ref_lpips.append(rl)
        if rm  is not None: ref_mae.append(rm)

    if len(scenes) > 1:
        def avg(lst): return sum(lst) / len(lst) if lst else None
        print(f"\n  {'-'*87}")
        print(f"\n  Scene: MEAN ({len(scenes)} scenes)")
        print_row("ReLightGS",
                  avg(ours_psnr), avg(ours_ssim), avg(ours_lpips), avg(ours_mae))
        print_row("GS-IR (paper)",
                  avg(ref_psnr),  avg(ref_ssim),  avg(ref_lpips),  avg(ref_mae))

    print("\n" + "=" * 90)

    print("\n  Per-envmap breakdown:")
    for scene in scenes:
        scene_dir = eval_root / scene
        print(f"\n    {scene}:")
        for env in ENVMAPS:
            d = load_json(scene_dir / f"metrics_relight_{env}.json")
            if d:
                print(f"      {env:<12} "
                      f"PSNR={fmt_f(d.get('PSNR')):>7}  "
                      f"SSIM={fmt_f(d.get('SSIM'), 4):>7}  "
                      f"LPIPS={fmt_f(d.get('LPIPS'), 4):>7}")
            else:
                print(f"      {env:<12} (no data yet)")

    print()


if __name__ == "__main__":
    main()

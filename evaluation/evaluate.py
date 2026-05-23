"""
evaluate.py — Compute Normal MAE or Relighting PSNR/SSIM/LPIPS.

Usage:
  # Relighting
  python evaluation/evaluate.py \
    --renders  evaluation/lego/relight/bridge/ \
    --gt-dir   datasets/TensoIR/lego/ \
    --mode     relight \
    --envmap   bridge \
    --scene    lego

  # Normal MAE
  python evaluation/evaluate.py \
    --renders  evaluation/lego/normal/ \
    --gt-dir   datasets/TensoIR/lego/ \
    --mode     normal \
    --scene    lego
"""

import argparse
import json
import os
import re
import sys
import warnings
from pathlib import Path

import numpy as np
from PIL import Image
from skimage.metrics import peak_signal_noise_ratio, structural_similarity

try:
    import lpips as lpips_lib
    import torch
    _LPIPS_AVAILABLE = True
except ImportError:
    _LPIPS_AVAILABLE = False
    warnings.warn("lpips/torch not found — LPIPS will be skipped. "
                  "Install with: pip install lpips")


def load_rgb(path: Path) -> np.ndarray:
    """Load image as float32 RGB in [0, 1]. Returns raw RGB (no compositing)."""
    return np.array(Image.open(path).convert("RGB"), dtype=np.float32) / 255.0


def load_gt_rgba(path: Path):
    """Load GT RGBA image. Returns (rgb [H,W,3], alpha_mask [H,W] bool)."""
    rgba = np.array(Image.open(path).convert("RGBA"), dtype=np.float32) / 255.0
    return rgba[..., :3], rgba[..., 3] > 0.5


def load_normal_pred(path: Path) -> np.ndarray:
    """Load predicted normal PNG (RGB) and decode to unit vectors."""
    img = np.array(Image.open(path).convert("RGB"), dtype=np.float32)
    n = img / 127.5 - 1.0
    norm = np.linalg.norm(n, axis=-1, keepdims=True)
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        n = np.where(norm > 1e-6, n / norm, 0.0)
    return n


def load_normal_gt(path: Path):
    """Load GT normal PNG (RGBA, TensoIR convention).
    Returns (normals [H,W,3], alpha_mask [H,W]) where alpha_mask is True for object pixels."""
    img_pil = Image.open(path)
    has_alpha = img_pil.mode in ("RGBA", "LA")
    rgba = np.array(img_pil.convert("RGBA"), dtype=np.float32)
    n = rgba[..., :3] / 127.5 - 1.0
    alpha = rgba[..., 3] / 255.0
    norm = np.linalg.norm(n, axis=-1, keepdims=True)
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        n = np.where(norm > 1e-6, n / norm, 0.0)
    # Valid object mask: alpha > 0.5 if alpha present, else use norm threshold
    mask = (alpha > 0.5) if has_alpha else (norm[..., 0] > 0.5)
    return n, mask


def index_from_stem(stem: str) -> int | None:
    """Extract integer index from stem like 'r_0', 'r_100'."""
    m = re.search(r"(\d+)$", stem)
    return int(m.group(1)) if m else None


def gt_relight_path(gt_dir: Path, idx: int, envmap: str) -> Path:
    """Resolve GT relighting image. Tries TensoIR Synthetic layout first, then flat."""
    # TensoIR Synthetic: test_NNN/rgba_<envmap>.png
    p = gt_dir / f"test_{idx:03d}" / f"rgba_{envmap}.png"
    if p.exists():
        return p
    # Flat fallback: test/r_<idx>.png
    return gt_dir / "test" / f"r_{idx}.png"


def gt_normal_path(gt_dir: Path, idx: int) -> Path:
    """Resolve GT normal image. Tries TensoIR Synthetic layout first, then flat."""
    # TensoIR Synthetic: test_NNN/normal.png
    p = gt_dir / f"test_{idx:03d}" / "normal.png"
    if p.exists():
        return p
    # Flat fallback: test/normals_r_<idx>.png
    return gt_dir / "test" / f"normals_r_{idx}.png"


def eval_relight(renders_dir: Path, gt_dir: Path, envmap: str) -> dict:
    psnr_vals, ssim_vals, lpips_vals = [], [], []

    lpips_fn = None
    if _LPIPS_AVAILABLE:
        lpips_fn = lpips_lib.LPIPS(net="alex").eval()

    render_files = sorted(renders_dir.glob("*.png"))
    if not render_files:
        sys.exit(f"No .png files found in {renders_dir}")

    skipped = 0
    for pred_path in render_files:
        idx = index_from_stem(pred_path.stem)
        if idx is None:
            warnings.warn(f"Cannot parse index from {pred_path.name}, skipping")
            skipped += 1
            continue

        gt_path = gt_relight_path(gt_dir, idx, envmap)
        if not gt_path.exists():
            warnings.warn(f"GT not found: {gt_path}, skipping")
            skipped += 1
            continue

        pred = load_rgb(pred_path)
        gt_rgb, gt_mask = load_gt_rgba(gt_path)

        if pred.shape[:2] != gt_rgb.shape[:2]:
            from PIL import Image as PILImage
            gt_img = PILImage.open(gt_path).convert("RGBA")
            gt_img = gt_img.resize((pred.shape[1], pred.shape[0]), PILImage.LANCZOS)
            gt_rgba = np.array(gt_img, dtype=np.float32) / 255.0
            gt_rgb  = gt_rgba[..., :3]
            gt_mask = gt_rgba[..., 3] > 0.5

        # Apply GT alpha mask to both images: background → black for both.
        # This ensures our IBL-colored background doesn't penalise the metrics.
        mask3 = gt_mask[..., np.newaxis]
        gt   = (gt_rgb  * mask3).clip(0.0, 1.0)
        pred = (pred    * mask3).clip(0.0, 1.0)

        psnr = peak_signal_noise_ratio(gt, pred, data_range=1.0)
        ssim = structural_similarity(gt, pred, channel_axis=2, data_range=1.0)
        psnr_vals.append(psnr)
        ssim_vals.append(ssim)

        if lpips_fn is not None:
            pred_t = torch.from_numpy(pred).permute(2, 0, 1).unsqueeze(0) * 2 - 1
            gt_t   = torch.from_numpy(gt).permute(2, 0, 1).unsqueeze(0) * 2 - 1
            with torch.no_grad():
                lp = lpips_fn(pred_t, gt_t).item()
            lpips_vals.append(lp)

    if not psnr_vals:
        sys.exit("No valid pairs computed — check GT paths.")

    result = {
        "n_frames": len(psnr_vals),
        "skipped": skipped,
        "PSNR": float(np.mean(psnr_vals)),
        "SSIM": float(np.mean(ssim_vals)),
    }
    if lpips_vals:
        result["LPIPS"] = float(np.mean(lpips_vals))
    else:
        result["LPIPS"] = None
    return result


def eval_normal(renders_dir: Path, gt_dir: Path) -> dict:
    mae_vals = []

    render_files = sorted(renders_dir.glob("*.png"))
    if not render_files:
        sys.exit(f"No .png files found in {renders_dir}")

    skipped = 0
    for pred_path in render_files:
        idx = index_from_stem(pred_path.stem)
        if idx is None:
            warnings.warn(f"Cannot parse index from {pred_path.name}, skipping")
            skipped += 1
            continue

        gt_path = gt_normal_path(gt_dir, idx)
        if not gt_path.exists():
            warnings.warn(f"GT normal not found: {gt_path}, skipping")
            skipped += 1
            continue

        pred_n = load_normal_pred(pred_path)
        gt_n, gt_mask = load_normal_gt(gt_path)

        if pred_n.shape[:2] != gt_n.shape[:2]:
            from PIL import Image as PILImage
            gt_pil = PILImage.open(gt_path).convert("RGBA")
            gt_pil = gt_pil.resize((pred_n.shape[1], pred_n.shape[0]), PILImage.LANCZOS)
            gt_rgba = np.array(gt_pil, dtype=np.float32)
            gt_raw = gt_rgba[..., :3] / 127.5 - 1.0
            gt_a   = gt_rgba[..., 3] / 255.0
            gt_norm_v = np.linalg.norm(gt_raw, axis=-1, keepdims=True)
            gt_n = np.where(gt_norm_v > 1e-6, gt_raw / gt_norm_v, 0.0)
            gt_mask = gt_a > 0.5

        # Use GT alpha mask as valid region (matches GS-IR evaluation protocol)
        valid = gt_mask & (np.linalg.norm(pred_n, axis=-1) > 0.5)

        if not valid.any():
            warnings.warn(f"No valid pixels for {pred_path.name}, skipping")
            skipped += 1
            continue

        dot = np.sum(pred_n[valid] * gt_n[valid], axis=-1).clip(-1.0, 1.0)
        mae_vals.extend(np.degrees(np.arccos(dot)).tolist())

    if not mae_vals:
        sys.exit("No valid normal pairs — check GT paths.")

    return {
        "n_frames": len(render_files) - skipped,
        "skipped": skipped,
        "Normal_MAE_deg": float(np.mean(mae_vals)),
    }


def main():
    ap = argparse.ArgumentParser(description="Evaluate ReLightGS renders against GT")
    ap.add_argument("--renders",  required=True, type=Path,
                    help="Directory containing predicted PNG frames")
    ap.add_argument("--gt-dir",   required=True, type=Path,
                    help="Root of TensoIR Synthetic scene (contains test/ sub-dir)")
    ap.add_argument("--mode",     required=True, choices=["relight", "normal"],
                    help="Evaluation mode")
    ap.add_argument("--scene",    required=True, help="Scene name (e.g. lego)")
    ap.add_argument("--envmap",   default="",    help="Envmap name for relight mode (e.g. bridge)")
    args = ap.parse_args()

    out_dir = Path("evaluation") / args.scene
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.mode == "relight":
        if not args.envmap:
            sys.exit("--envmap is required for relight mode")
        print(f"Evaluating relighting ({args.envmap}) …")
        metrics = eval_relight(args.renders, args.gt_dir, args.envmap)
        out_json = out_dir / f"metrics_relight_{args.envmap}.json"
        print(f"  PSNR:  {metrics['PSNR']:.2f} dB")
        print(f"  SSIM:  {metrics['SSIM']:.4f}")
        if metrics["LPIPS"] is not None:
            print(f"  LPIPS: {metrics['LPIPS']:.4f}")
        else:
            print("  LPIPS: N/A (lpips not installed)")
        print(f"  n_frames: {metrics['n_frames']}  skipped: {metrics['skipped']}")

    else:
        print("Evaluating normals …")
        metrics = eval_normal(args.renders, args.gt_dir)
        out_json = out_dir / "metrics_normal.json"
        print(f"  Normal MAE: {metrics['Normal_MAE_deg']:.2f}°")
        print(f"  n_frames: {metrics['n_frames']}  skipped: {metrics['skipped']}")

    with open(out_json, "w") as f:
        json.dump(metrics, f, indent=2)
    print(f"Saved metrics to {out_json}")


if __name__ == "__main__":
    main()

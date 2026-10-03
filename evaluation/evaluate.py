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
from math import exp
from pathlib import Path

import numpy as np
from PIL import Image

try:
    import lpips as lpips_lib
    import torch
    import torch.nn.functional as F
    _LPIPS_AVAILABLE = True
except ImportError:
    _LPIPS_AVAILABLE = False
    warnings.warn("lpips/torch not found — LPIPS will be skipped. "
                  "Install with: pip install lpips")


# ---------------------------------------------------------------------------
# SSIM — exact copy of external/GS-IR/utils/loss_utils.py
# Zero-padding, 11×11 Gaussian window, sigma=1.5, C1=0.01², C2=0.03²
# ---------------------------------------------------------------------------
def _gaussian_window(window_size: int, sigma: float) -> "torch.Tensor":
    gauss = torch.Tensor(
        [exp(-((x - window_size // 2) ** 2) / float(2 * sigma ** 2)) for x in range(window_size)]
    )
    return gauss / gauss.sum()


def _create_window(window_size: int, channel: int) -> "torch.Tensor":
    _1d = _gaussian_window(window_size, 1.5).unsqueeze(1)
    _2d = _1d.mm(_1d.t()).float().unsqueeze(0).unsqueeze(0)
    return _2d.expand(channel, 1, window_size, window_size).contiguous()


def _torch_ssim(img1: "torch.Tensor", img2: "torch.Tensor", window_size: int = 11) -> float:
    """SSIM identical to GS-IR loss_utils.ssim — zero-padded conv, [C,H,W] or [1,C,H,W] input."""
    if img1.dim() == 3:
        img1, img2 = img1.unsqueeze(0), img2.unsqueeze(0)
    channel = img1.size(1)
    window = _create_window(window_size, channel).to(img1.device).type_as(img1)
    pad = window_size // 2
    mu1 = F.conv2d(img1, window, padding=pad, groups=channel)
    mu2 = F.conv2d(img2, window, padding=pad, groups=channel)
    mu1_sq, mu2_sq, mu1_mu2 = mu1 ** 2, mu2 ** 2, mu1 * mu2
    s1 = F.conv2d(img1 * img1, window, padding=pad, groups=channel) - mu1_sq
    s2 = F.conv2d(img2 * img2, window, padding=pad, groups=channel) - mu2_sq
    s12 = F.conv2d(img1 * img2, window, padding=pad, groups=channel) - mu1_mu2
    C1, C2 = 0.01 ** 2, 0.03 ** 2
    ssim_map = ((2 * mu1_mu2 + C1) * (2 * s12 + C2)) / ((mu1_sq + mu2_sq + C1) * (s1 + s2 + C2))
    return float(ssim_map.mean().item())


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


def gt_relight_path(gt_dir: Path, idx: int, envmap: str, split: str = "test") -> Path:
    """Resolve GT relighting image. Tries TensoIR Synthetic layout first, then flat."""
    # TensoIR Synthetic: <split>_NNN/rgba_<envmap>.png (split = test, or val for calibration)
    p = gt_dir / f"{split}_{idx:03d}" / f"rgba_{envmap}.png"
    if p.exists():
        return p
    # Flat fallback: test/r_<idx>.png
    return gt_dir / "test" / f"r_{idx}.png"


def gt_normal_path(gt_dir: Path, idx: int, split: str = "test") -> Path:
    """Resolve GT normal image. Tries TensoIR Synthetic layout first, then flat."""
    # TensoIR Synthetic: <split>_NNN/normal.png
    p = gt_dir / f"{split}_{idx:03d}" / "normal.png"
    if p.exists():
        return p
    # Flat fallback: test/normals_r_<idx>.png
    return gt_dir / "test" / f"normals_r_{idx}.png"


def eval_relight(renders_dir: Path, gt_dir: Path, envmap: str, split: str = "test") -> dict:
    psnr_vals, ssim_vals, lpips_vals = [], [], []

    lpips_fn = None
    if _LPIPS_AVAILABLE:
        lpips_fn = lpips_lib.LPIPS(net="vgg").cuda().eval()  # vgg matches GS-IR paper protocol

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

        gt_path = gt_relight_path(gt_dir, idx, envmap, split)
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

        # Exact GS-IR protocol: full image comparison, no alpha masking.
        # Render background must be black (skybox disabled in eval preset).
        gt   = gt_rgb.clip(0.0, 1.0)
        pred = pred.clip(0.0, 1.0)

        # GS-IR computes PSNR per R/G/B channel separately, then averages —
        # matching utils/image_utils.py: view(C, -1).mean(1) then log10.
        mse_per_ch = np.mean((pred.transpose(2, 0, 1) - gt.transpose(2, 0, 1)) ** 2, axis=(1, 2))
        psnr = float(np.mean(20.0 * np.log10(1.0 / np.sqrt(mse_per_ch))))
        # Exact GS-IR SSIM: torch zero-padded conv, 11×11 Gaussian, C1=0.01², C2=0.03²
        pred_t = torch.from_numpy(pred).permute(2, 0, 1).cuda()
        gt_t   = torch.from_numpy(gt).permute(2, 0, 1).cuda()
        ssim = _torch_ssim(gt_t, pred_t)
        psnr_vals.append(psnr)
        ssim_vals.append(ssim)

        if lpips_fn is not None:
            # Pass [3,H,W] without batch dim — matches GS-IR's relight_eval.py exactly
            with torch.no_grad():
                lp = lpips_fn(gt_t, pred_t).mean().item()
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


_NORMAL_BG = np.array([0.0, 0.0, 1.0])  # float64, matches GS-IR numpy default


def _decode_composite_normalize(raw_rgb: np.ndarray, alpha: np.ndarray) -> np.ndarray:
    """Decode uint8 normal RGB → [-1,1], composite with [0,0,1] bg using continuous alpha,
    then normalize. Matches GS-IR normal_eval.py order exactly."""
    n = (raw_rgb / 255.0 - 0.5) * 2.0          # decode, no pre-normalize
    comp = n * alpha + _NORMAL_BG * (1.0 - alpha)  # composite
    norm = np.linalg.norm(comp, axis=-1, keepdims=True)
    return comp / np.where(norm > 1e-6, norm, 1.0)  # normalize after composite


def eval_normal(renders_dir: Path, gt_dir: Path, split: str = "test") -> dict:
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

        gt_path = gt_normal_path(gt_dir, idx, split)
        if not gt_path.exists():
            warnings.warn(f"GT normal not found: {gt_path}, skipping")
            skipped += 1
            continue

        # Load GT RGBA as raw uint8 — continuous alpha, no pre-normalization (GS-IR exact)
        gt_rgba = np.array(Image.open(gt_path).convert("RGBA"))        # [H,W,4] uint8
        gt_alpha = gt_rgba[..., 3:4] / 255.0                           # [H,W,1] float64

        # Load pred RGB as raw uint8
        pred_rgb = np.array(Image.open(pred_path).convert("RGB"))      # [H,W,3] uint8

        # Resize GT to pred resolution if needed
        if pred_rgb.shape[:2] != gt_rgba.shape[:2]:
            from PIL import Image as PILImage
            gt_pil = PILImage.open(gt_path).convert("RGBA")
            gt_pil = gt_pil.resize((pred_rgb.shape[1], pred_rgb.shape[0]), PILImage.LANCZOS)
            gt_rgba  = np.array(gt_pil)
            gt_alpha = gt_rgba[..., 3:4] / 255.0

        # Composite with [0,0,1] background then normalize — matches GS-IR normal_eval.py
        gt_comp   = _decode_composite_normalize(gt_rgba[..., :3],  gt_alpha)
        pred_comp = _decode_composite_normalize(pred_rgb,           gt_alpha)

        dot = np.sum(pred_comp * gt_comp, axis=-1).clip(-1.0, 1.0)
        mae_vals.append(float(np.mean(np.degrees(np.arccos(dot)))))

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
    ap.add_argument("--split",    default="test", choices=["test", "val"],
                    help="GT split: test (reported metrics) or val (held-out calibration, e.g. exposure sweep)")
    ap.add_argument("--out-root", default="evaluation", type=Path,
                    help="Metrics are written to <out-root>/<scene>/ (default keeps the canonical location)")
    args = ap.parse_args()

    out_dir = args.out_root / args.scene
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.mode == "relight":
        if not args.envmap:
            sys.exit("--envmap is required for relight mode")
        print(f"Evaluating relighting ({args.envmap}) …")
        metrics = eval_relight(args.renders, args.gt_dir, args.envmap, args.split)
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
        metrics = eval_normal(args.renders, args.gt_dir, args.split)
        out_json = out_dir / "metrics_normal.json"
        print(f"  Normal MAE: {metrics['Normal_MAE_deg']:.2f}°")
        print(f"  n_frames: {metrics['n_frames']}  skipped: {metrics['skipped']}")

    with open(out_json, "w") as f:
        json.dump(metrics, f, indent=2)
    print(f"Saved metrics to {out_json}")


if __name__ == "__main__":
    main()

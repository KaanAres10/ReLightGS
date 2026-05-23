"""
compare.py — Side-by-side visual comparison of GT vs. our renders.

Usage:
  # Relighting comparison for one envmap
  python evaluation/compare.py \
    --renders evaluation/lego/relight/bridge/ \
    --gt-dir  datasets/TensoIR/lego/ \
    --mode    relight \
    --envmap  bridge \
    --scene   lego

  # Normal comparison
  python evaluation/compare.py \
    --renders evaluation/lego/normal/ \
    --gt-dir  datasets/TensoIR/lego/ \
    --mode    normal \
    --scene   lego

Output: evaluation/<scene>/compare/<mode>/<envmap>/<stem>.png
        evaluation/<scene>/compare/<mode>/<envmap>/strip.png  (all frames in one row)
"""

import argparse
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


# ── helpers ──────────────────────────────────────────────────────────────────

def index_from_stem(stem: str):
    m = re.search(r"(\d+)$", stem)
    return int(m.group(1)) if m else None


def gt_relight_path(gt_dir: Path, idx: int, envmap: str) -> Path:
    p = gt_dir / f"test_{idx:03d}" / f"rgba_{envmap}.png"
    if p.exists():
        return p
    return gt_dir / "test" / f"r_{idx}.png"


def gt_normal_path(gt_dir: Path, idx: int) -> Path:
    p = gt_dir / f"test_{idx:03d}" / "normal.png"
    if p.exists():
        return p
    return gt_dir / "test" / f"normals_r_{idx}.png"


def load_rgb(path: Path) -> np.ndarray:
    """Load as uint8 RGB [H,W,3]."""
    return np.array(Image.open(path).convert("RGB"))


def load_gt_rgba_as_rgb(path: Path, bg=(255, 255, 255)) -> np.ndarray:
    """Load GT RGBA and composite over bg colour → uint8 RGB [H,W,3]."""
    rgba = np.array(Image.open(path).convert("RGBA"), dtype=np.float32)
    alpha = rgba[..., 3:4] / 255.0
    rgb   = rgba[..., :3]
    bg_f  = np.array(bg, dtype=np.float32)
    out   = (rgb * alpha + bg_f * (1.0 - alpha)).clip(0, 255).astype(np.uint8)
    return out


def load_gt_normal_as_rgb(path: Path) -> np.ndarray:
    """Load GT normal RGBA; alpha=0 pixels → neutral grey (128,128,128)."""
    rgba  = np.array(Image.open(path).convert("RGBA"))
    alpha = rgba[..., 3:4]
    rgb   = rgba[..., :3].copy()
    mask  = (alpha < 128)[..., 0]
    rgb[mask] = 128          # neutral grey for background
    return rgb


def make_label_bar(width: int, text: str, height: int = 22,
                   bg=(30, 30, 30), fg=(240, 240, 240)) -> np.ndarray:
    """Render a label bar above an image panel."""
    bar = Image.new("RGB", (width, height), bg)
    draw = ImageDraw.Draw(bar)
    try:
        font = ImageFont.truetype("arial.ttf", 13)
    except Exception:
        font = ImageFont.load_default()
    bbox = draw.textbbox((0, 0), text, font=font)
    tx = (width - (bbox[2] - bbox[0])) // 2
    ty = (height - (bbox[3] - bbox[1])) // 2
    draw.text((tx, ty), text, fill=fg, font=font)
    return np.array(bar)


def side_by_side(left: np.ndarray, right: np.ndarray,
                 label_l: str, label_r: str,
                 sep: int = 4, label_h: int = 22) -> np.ndarray:
    """Stack [label | image] for left and right, then join horizontally."""
    h = max(left.shape[0], right.shape[0])
    # Pad shorter image to same height
    def pad_h(img, target_h):
        if img.shape[0] < target_h:
            pad = np.full((target_h - img.shape[0], img.shape[1], 3), 128, dtype=np.uint8)
            img = np.concatenate([img, pad], axis=0)
        return img
    left  = pad_h(left,  h)
    right = pad_h(right, h)

    bar_l = make_label_bar(left.shape[1],  label_l, label_h)
    bar_r = make_label_bar(right.shape[1], label_r, label_h)

    col_l = np.concatenate([bar_l, left],  axis=0)
    col_r = np.concatenate([bar_r, right], axis=0)

    sep_col = np.full((col_l.shape[0], sep, 3), 60, dtype=np.uint8)
    return np.concatenate([col_l, sep_col, col_r], axis=1)


# ── main ─────────────────────────────────────────────────────────────────────

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--renders", required=True, type=Path)
    ap.add_argument("--gt-dir",  required=True, type=Path)
    ap.add_argument("--mode",    required=True, choices=["relight", "normal"])
    ap.add_argument("--scene",   required=True)
    ap.add_argument("--envmap",  default="")
    args = ap.parse_args()

    mode_label = args.envmap if args.mode == "relight" else "normal"
    out_dir = Path("evaluation") / args.scene / "compare" / args.mode
    if args.mode == "relight":
        out_dir = out_dir / args.envmap
    out_dir.mkdir(parents=True, exist_ok=True)

    render_files = sorted(args.renders.glob("*.png"))
    if not render_files:
        sys.exit(f"No .png files in {args.renders}")

    panels = []
    for pred_path in render_files:
        idx = index_from_stem(pred_path.stem)
        if idx is None:
            print(f"  skip {pred_path.name} (no index)")
            continue

        if args.mode == "relight":
            gt_path = gt_relight_path(args.gt_dir, idx, args.envmap)
        else:
            gt_path = gt_normal_path(args.gt_dir, idx)

        if not gt_path.exists():
            print(f"  skip {pred_path.name} (GT missing: {gt_path})")
            continue

        # Load images
        ours = load_rgb(pred_path)
        if args.mode == "relight":
            gt = load_gt_rgba_as_rgb(gt_path, bg=(255, 255, 255))
        else:
            gt = load_gt_normal_as_rgb(gt_path)

        # Resize GT to match our render if needed
        if gt.shape[:2] != ours.shape[:2]:
            gt_pil = Image.fromarray(gt).resize(
                (ours.shape[1], ours.shape[0]), Image.LANCZOS)
            gt = np.array(gt_pil)

        panel = side_by_side(gt, ours,
                             label_l=f"GT  (frame {idx})",
                             label_r=f"Ours (frame {idx})")
        panels.append(panel)

        out_path = out_dir / f"{pred_path.stem}.png"
        Image.fromarray(panel).save(out_path)
        print(f"  saved {out_path}")

    if not panels:
        sys.exit("No valid pairs found.")

    # Vertical strip: stack all frames
    strip = np.concatenate(panels, axis=0)
    strip_path = out_dir / "strip.png"
    Image.fromarray(strip).save(strip_path)
    print(f"  saved strip -> {strip_path}")


if __name__ == "__main__":
    main()

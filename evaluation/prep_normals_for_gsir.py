"""
prep_normals_for_gsir.py
Convert our normal PNGs to GS-IR's expected format:
  - Background pixels (GT alpha < 128) → [128, 128, 255]  (GS-IR's bg sentinel)
  - Saved as {idx:05d}_normal.png AND {idx:05d}_from_depth.png

Usage:
  python evaluation/prep_normals_for_gsir.py \
      evaluation/<scene>/normal  \
      datasets/TensoIR/<scene>   \
      evaluation/<scene>/gsir_output/normal
"""

import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

src_dir   = Path(sys.argv[1])
gt_dir    = Path(sys.argv[2])
stage_dir = Path(sys.argv[3])
stage_dir.mkdir(parents=True, exist_ok=True)

BG = np.array([128, 128, 255], dtype=np.uint8)

staged = 0
for pred_path in sorted(src_dir.glob("*.png")):
    m = re.search(r"(\d+)$", pred_path.stem)
    if not m:
        continue
    idx = int(m.group(1))

    gt_path = gt_dir / f"test_{idx:03d}" / "normal.png"
    if not gt_path.exists():
        continue

    gt_alpha = np.array(Image.open(gt_path).convert("RGBA"))[..., 3]
    bg_mask  = gt_alpha < 128

    pred = np.array(Image.open(pred_path).convert("RGB"))
    pred[bg_mask] = BG

    img = Image.fromarray(pred, "RGB")
    img.save(stage_dir / f"{idx:05d}_normal.png")
    img.save(stage_dir / f"{idx:05d}_from_depth.png")
    staged += 1

print(f"Staged {staged} frames -> {stage_dir}")

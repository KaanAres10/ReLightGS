"""
auto_segment.py  —  Semantic segmentation via Grounded-SAM-2.

Reads view_*.bmp renders + ids_*.bin Gaussian-ID maps from --input,
writes mask_*.bin per-pixel uint16 class labels + label_classes.json to --output.

Setup (run once from repo root):
    cd external/Grounded-SAM-2
    pip install -e .
    pip install -e grounding_dino
    cd checkpoints      && bash download_ckpts.sh   && cd ..
    cd gdino_checkpoints && bash download_ckpts.sh  && cd ..

Usage:
    python tools/auto_segment.py --input autolabel/views --output autolabel/masks

Optional flags:
    --sam2-cfg     configs/sam2.1/sam2.1_hiera_l.yaml   (relative to Grounded-SAM-2 root)
    --sam2-ckpt    checkpoints/sam2.1_hiera_large.pt
    --gdino-cfg    grounding_dino/groundingdino/config/GroundingDINO_SwinT_OGC.py
    --gdino-ckpt   gdino_checkpoints/groundingdino_swint_ogc.pth
    --box-thr      0.30
    --text-thr     0.20
    --device       cuda

Class IDs (written into mask_*.bin, read by C++ AutoLabeler):
    0  = unlabelled (no Gaussian override)
    1  = floor / wall / ceiling
    2  = wood / fabric
    3  = table / chair / plastic
    4  = metal
    5  = glass / window
    6  = stone / concrete / tile
    7  = plant
    8  = background
  100  = generic_object  (default when GDINO label not recognized)
"""

import argparse
import json
import os
import struct
import sys
import tempfile
from pathlib import Path

import numpy as np

# ---------------------------------------------------------------------------
# Grounded-SAM-2 root
# ---------------------------------------------------------------------------

REPO_ROOT = Path(__file__).resolve().parent.parent           # ReLightGS-Vulkan/
GSAM2_ROOT = REPO_ROOT / "external" / "Grounded-SAM-2"

# Add to sys.path so we can import from the submodule directly.
if str(GSAM2_ROOT) not in sys.path:
    sys.path.insert(0, str(GSAM2_ROOT))
if str(GSAM2_ROOT / "grounding_dino") not in sys.path:
    sys.path.insert(0, str(GSAM2_ROOT / "grounding_dino"))

# ---------------------------------------------------------------------------
# Class vocabulary
# ---------------------------------------------------------------------------

# Each term fed to GroundingDINO as a "." separated prompt.
TEXT_PROMPT = (
    "floor . wall . ceiling . wood . fabric . sofa . table . chair . plastic . "
    "metal . steel . iron . glass . window . mirror . "
    "stone . concrete . tile . plant . tree . background . "
    "lego . brick . toy"
)

# Map GDINO-returned phrase (lower-case, stripped) → our class ID.
LABEL_TO_ID: dict[str, int] = {
    "floor": 1,    "wall": 1,     "ceiling": 1,
    "wood": 2,     "fabric": 2,   "sofa": 2,
    "table": 3,    "chair": 3,    "plastic": 3,
    "metal": 4,    "steel": 4,    "iron": 4,
    "glass": 5,    "window": 5,   "mirror": 5,
    "stone": 6,    "concrete": 6, "tile": 6,
    "plant": 7,    "tree": 7,
    "background": 8,
    "lego": 9,     "brick": 9,    "toy": 9,
}

LABEL_CLASSES = {
    0: "unlabelled",
    1: "floor_wall_ceiling",
    2: "wood_fabric",
    3: "table_chair_plastic",
    4: "metal",
    5: "glass_window",
    6: "stone_concrete",
    7: "plant",
    8: "background",
    9: "lego",
    100: "generic_object",
}

DEFAULT_CLASS_ID = 100   # assigned when GDINO label doesn't match any key


# ---------------------------------------------------------------------------
# I/O helpers
# ---------------------------------------------------------------------------

def load_bmp_as_numpy(path: str) -> np.ndarray:
    """Load a BMP written by AutoLabeler::saveRgbBmp (24-bit, top-down) as HWC uint8."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise ValueError(f"Not a BMP: {path}")
    offset = struct.unpack_from("<I", data, 10)[0]
    w      = struct.unpack_from("<i", data, 18)[0]
    h_raw  = struct.unpack_from("<i", data, 22)[0]
    bpp    = struct.unpack_from("<H", data, 28)[0]
    if bpp != 24:
        raise ValueError(f"Only 24-bit BMP supported (got {bpp}-bit): {path}")
    top_down = h_raw < 0
    h = abs(h_raw)
    row_bytes = ((w * 3 + 3) // 4) * 4
    pix = np.frombuffer(data[offset:offset + row_bytes * h], dtype=np.uint8).reshape(h, row_bytes)
    rgb = np.stack([pix[:, x*3+2] for x in range(w)], axis=-1)   # R channel
    g   = np.stack([pix[:, x*3+1] for x in range(w)], axis=-1)
    b   = np.stack([pix[:, x*3+0] for x in range(w)], axis=-1)
    img = np.stack([rgb, g, b], axis=-1)
    if not top_down:
        img = img[::-1].copy()
    return img   # HWC uint8, RGB


def save_mask_bin(path: str, mask: np.ndarray) -> None:
    """Write a (H, W) uint16 label map in the format AutoLabeler::loadMaskBin expects."""
    h, w = mask.shape
    with open(path, "wb") as f:
        f.write(struct.pack("<II", w, h))
        f.write(mask.astype(np.uint16).tobytes())


# Matches the palette in lit.comp switch(classId).
_LABEL_PALETTE: dict[int, tuple[int, int, int]] = {
    0:   (128, 128, 128),  # unlabelled  - grey
    1:   (204, 179, 128),  # floor/wall  - tan
    2:   (153,  89,  38),  # wood/fabric - brown
    3:   ( 77, 153, 230),  # table/chair - blue
    4:   (191, 191, 204),  # metal       - silver
    5:   (128, 217, 242),  # glass       - cyan
    6:   (140, 128, 115),  # stone       - grey-brown
    7:   ( 51, 179,  51),  # plant       - green
    8:   ( 38,  38,  64),  # background  - dark blue
    9:   (255,  26,  26),  # lego        - red
    100: (230, 153,  26),  # generic     - orange
}


def smooth_mask(mask: np.ndarray, dilation_radius: int = 9, min_region_px: int = 150) -> np.ndarray:
    """
    Two-pass spatial cleanup:
      1. Dilate each class outward to fill unlabelled (0) gaps at splat boundaries.
      2. Remove tiny isolated blobs and backfill with the dilated neighbourhood.
    """
    from PIL import Image as PILImage, ImageFilter

    size = 2 * dilation_radius + 1

    # Build a priority-ordered dilation map (higher-priority classes overwrite).
    # Lego (9) is last so it wins over generic assignments on boundaries.
    priority = [8, 1, 2, 3, 6, 7, 100, 4, 5, 9]
    dilated_map = np.zeros_like(mask)
    for cid in priority:
        region = (mask == cid)
        if not region.any():
            continue
        binary = (region.astype(np.uint8) * 255)
        dilated = np.array(
            PILImage.fromarray(binary, 'L').filter(ImageFilter.MaxFilter(size))
        ) > 0
        dilated_map[dilated] = cid

    # Fill only originally-unlabelled pixels.
    result = mask.copy()
    result[result == 0] = dilated_map[result == 0]

    # Remove small isolated regions (noise splats with wrong class).
    try:
        from scipy import ndimage
        rebuild_needed = False
        for cid in set(int(v) for v in np.unique(result)) - {0}:
            region = (result == cid)
            labeled, n = ndimage.label(region)
            for comp in range(1, n + 1):
                comp_mask = (labeled == comp)
                if int(comp_mask.sum()) < min_region_px:
                    result[comp_mask] = 0
                    rebuild_needed = True
        if rebuild_needed:
            result[result == 0] = dilated_map[result == 0]
    except ImportError:
        pass  # scipy not available; dilation alone still helps

    return result


def save_mask_png(path: str, mask: np.ndarray, overlay: np.ndarray | None = None) -> None:
    """Save a colourised label mask as PNG, optionally blended with the source image."""
    from PIL import Image as PILImage
    h, w = mask.shape
    rgb = np.zeros((h, w, 3), dtype=np.uint8)
    for cid, color in _LABEL_PALETTE.items():
        rgb[mask == cid] = color
    # Any class not in palette defaults to the generic_object color.
    unlisted = ~np.isin(mask, list(_LABEL_PALETTE.keys()))
    rgb[unlisted] = _LABEL_PALETTE[100]

    if overlay is not None:
        # Alpha-blend: 60% label color, 40% original image.
        rgb = (rgb * 0.6 + overlay[:h, :w] * 0.4).astype(np.uint8)

    PILImage.fromarray(rgb, "RGB").save(path)


# ---------------------------------------------------------------------------
# Model state  (loaded once, reused across views)
# ---------------------------------------------------------------------------

_models_loaded   = False
_sam2_predictor  = None
_grounding_model = None
_device          = "cpu"


def load_models(sam2_cfg: str, sam2_ckpt: str,
                gdino_cfg: str, gdino_ckpt: str,
                device: str) -> None:
    global _models_loaded, _sam2_predictor, _grounding_model, _device

    if _models_loaded:
        return

    _device = device
    gsam2 = str(GSAM2_ROOT)

    orig_dir = os.getcwd()
    try:
        import torch
        # Set working directory to Grounded-SAM-2 root so relative config paths resolve.
        os.chdir(gsam2)

        from sam2.build_sam import build_sam2
        from sam2.sam2_image_predictor import SAM2ImagePredictor
        from groundingdino.util.inference import load_model as gdino_load

        print(f"Loading SAM2 from {sam2_ckpt} …")
        sam2_model = build_sam2(sam2_cfg, sam2_ckpt, device=device)
        _sam2_predictor = SAM2ImagePredictor(sam2_model)

        print(f"Loading GroundingDINO from {gdino_ckpt} …")
        _grounding_model = gdino_load(
            model_config_path=gdino_cfg,
            model_checkpoint_path=gdino_ckpt,
            device=device,
        )

        _models_loaded = True
        print("Models loaded.")

    except Exception as e:
        print(f"[WARN] Could not load Grounded-SAM-2 models: {e}", file=sys.stderr)
        print("[WARN] Falling back to placeholder (all-zero masks).", file=sys.stderr)
        _models_loaded = False

    finally:
        os.chdir(orig_dir)


# ---------------------------------------------------------------------------
# Segmentation
# ---------------------------------------------------------------------------

def phrase_to_id(phrase: str) -> int:
    """Map a GDINO-returned text phrase to our semantic class ID."""
    phrase = phrase.lower().strip().rstrip(".")
    # Try exact match first, then substring match.
    if phrase in LABEL_TO_ID:
        return LABEL_TO_ID[phrase]
    for key, cid in LABEL_TO_ID.items():
        if key in phrase or phrase in key:
            return cid
    return DEFAULT_CLASS_ID


def segment_image(rgb_np: np.ndarray,
                  box_threshold: float = 0.30,
                  text_threshold: float = 0.20) -> np.ndarray:
    """
    Run Grounded-SAM-2 on an HWC uint8 RGB image.
    Returns a (H, W) uint16 array of class IDs.
    """
    h, w = rgb_np.shape[:2]
    out = np.zeros((h, w), dtype=np.uint16)

    if not _models_loaded:
        return out   # placeholder: all unlabelled

    try:
        import torch
        from torchvision.ops import box_convert
        from groundingdino.util.inference import predict as gdino_predict, load_image as gdino_load_image
        from PIL import Image as PILImage

        orig_dir = os.getcwd()
        os.chdir(str(GSAM2_ROOT))
        try:
            # Convert numpy → PIL → GroundingDINO tensor via cross-platform temp file
            pil_img = PILImage.fromarray(rgb_np, "RGB")
            fd, tmp_path = tempfile.mkstemp(suffix=".jpg")
            os.close(fd)
            try:
                pil_img.save(tmp_path)
                image_source, image_tensor = gdino_load_image(tmp_path)
            finally:
                os.unlink(tmp_path)

            # GroundingDINO detection
            boxes, confidences, labels = gdino_predict(
                model=_grounding_model,
                image=image_tensor,
                caption=TEXT_PROMPT,
                box_threshold=box_threshold,
                text_threshold=text_threshold,
                device=_device,
            )

            if len(boxes) == 0:
                return out

            # boxes are in [cx, cy, w, h] normalised → convert to [x0,y0,x1,y1] pixels
            boxes_px = box_convert(
                boxes * torch.tensor([w, h, w, h], dtype=torch.float32),
                in_fmt="cxcywh", out_fmt="xyxy"
            ).numpy()

            # SAM2 prediction (one mask per detected box)
            _sam2_predictor.set_image(image_source)

            device_type = "cuda" if "cuda" in _device else "cpu"
            ctx = torch.autocast(device_type=device_type, dtype=torch.bfloat16)
            if device_type == "cuda" and torch.cuda.is_available():
                ctx.__enter__()

            masks, scores, _ = _sam2_predictor.predict(
                point_coords=None,
                point_labels=None,
                box=boxes_px,
                multimask_output=False,
            )

            if device_type == "cuda" and torch.cuda.is_available():
                ctx.__exit__(None, None, None)

            # masks shape: (N, 1, H, W) bool
            if masks.ndim == 4:
                masks = masks[:, 0]   # → (N, H, W)

            # Sort detections by confidence (ascending) so high-confidence overwrites.
            order = np.argsort(confidences.numpy())
            for idx in order:
                cid = phrase_to_id(labels[idx])
                out[masks[idx].astype(bool)] = cid

        finally:
            os.chdir(orig_dir)

    except Exception as e:
        print(f"[WARN] Segmentation error: {e}", file=sys.stderr)

    return out


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def parse_args():
    p = argparse.ArgumentParser()
    p.add_argument("--test-image", default=None,
                   help="Run on a single image and exit (any PIL-readable format). "
                        "--input/--output are not required in this mode.")
    p.add_argument("--input",     default=None,
                   help="Directory with view_*.bmp files")
    p.add_argument("--output",    default=None,
                   help="Output directory for mask_*.bin files")
    p.add_argument("--sam2-cfg",  default="configs/sam2.1/sam2.1_hiera_l.yaml",
                   help="SAM2 config path (relative to Grounded-SAM-2 root)")
    p.add_argument("--sam2-ckpt", default="checkpoints/sam2.1_hiera_large.pt",
                   help="SAM2 checkpoint path (relative to Grounded-SAM-2 root)")
    p.add_argument("--gdino-cfg", default="grounding_dino/groundingdino/config/GroundingDINO_SwinT_OGC.py",
                   help="GroundingDINO config path (relative to Grounded-SAM-2 root)")
    p.add_argument("--gdino-ckpt",default="gdino_checkpoints/groundingdino_swint_ogc.pth",
                   help="GroundingDINO checkpoint path (relative to Grounded-SAM-2 root)")
    p.add_argument("--box-thr",   type=float, default=0.30)
    p.add_argument("--text-thr",  type=float, default=0.20)
    p.add_argument("--device",    default="cuda",
                   help="torch device ('cuda' or 'cpu')")
    return p.parse_args()


def main():
    args = parse_args()

    # Resolve checkpoint paths relative to Grounded-SAM-2 root.
    def resolve(p):
        fp = Path(p)
        return str(fp) if fp.is_absolute() else str(GSAM2_ROOT / p)

    load_models(
        sam2_cfg  = args.sam2_cfg,
        sam2_ckpt = resolve(args.sam2_ckpt),
        gdino_cfg = resolve(args.gdino_cfg),
        gdino_ckpt= resolve(args.gdino_ckpt),
        device    = args.device,
    )

    # ── single-image test mode ────────────────────────────────────────────────
    if args.test_image:
        from PIL import Image as PILImage
        img_path = args.test_image
        rgb = np.array(PILImage.open(img_path).convert("RGB"), dtype=np.uint8)
        print(f"Testing on {img_path}  ({rgb.shape[1]}x{rgb.shape[0]})")

        mask = segment_image(rgb, args.box_thr, args.text_thr)
        mask = smooth_mask(mask)

        out_png = str(Path(img_path).with_suffix("")) + "_labels.png"
        save_mask_png(out_png, mask, overlay=rgb)

        unique = {int(v): LABEL_CLASSES.get(int(v), "unknown")
                  for v in np.unique(mask)}
        print(f"Labels found: {unique}")
        print(f"Saved: {out_png}")
        return

    # ── batch mode ────────────────────────────────────────────────────────────
    if not args.input or not args.output:
        print("error: --input and --output are required in batch mode", file=sys.stderr)
        sys.exit(1)

    os.makedirs(args.output, exist_ok=True)

    view_files = sorted(
        f for f in os.listdir(args.input)
        if f.startswith("view_") and f.endswith(".bmp")
    )

    if not view_files:
        print(f"No view_*.bmp files found in {args.input}", file=sys.stderr)
        sys.exit(1)

    print(f"Segmenting {len(view_files)} views  [models_loaded={_models_loaded}]")

    for vf in view_files:
        idx      = vf[5:8]   # "view_000.bmp" → "000"
        bmp_path = os.path.join(args.input, vf)
        out_path = os.path.join(args.output, f"mask_{idx}.bin")

        try:
            rgb = load_bmp_as_numpy(bmp_path)
        except Exception as e:
            print(f"  [{idx}] BMP load error: {e}", file=sys.stderr)
            # Write zero mask matching a default size.
            save_mask_bin(out_path, np.zeros((64, 64), dtype=np.uint16))
            continue

        mask = segment_image(rgb, args.box_thr, args.text_thr)
        save_mask_bin(out_path, mask)

        png_path = os.path.join(args.output, f"mask_{idx}.png")
        save_mask_png(png_path, mask, overlay=rgb)

        n_labelled = int((mask > 0).sum())
        print(f"  [{idx}] {rgb.shape[1]}x{rgb.shape[0]}  labelled_px={n_labelled}  → {out_path}  viz={png_path}")

    # Write class map
    classes_path = os.path.join(args.output, "label_classes.json")
    with open(classes_path, "w") as f:
        json.dump({str(k): v for k, v in LABEL_CLASSES.items()}, f, indent=2)
    print(f"Wrote {classes_path}")


if __name__ == "__main__":
    main()

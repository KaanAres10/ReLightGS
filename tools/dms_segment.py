"""
DMS material segmentation — replaces auto_segment.py.

Usage:
    python dms_segment.py --input autolabel/views --output autolabel/masks
                          [--model tools/DMS46_v1.pt] [--device cuda]

Input:  view_NNN.bmp  (RGB renders from the Vulkan renderer)
Output: mask_NNN.bin      (uint32 w, uint32 h, uint16[w*h] DMS class IDs)
        mask_NNN_vis.png  (side-by-side: original RGB | false-colour material labels)

The binary format is identical to what AutoLabeler::loadMaskBin() expects.
"""

import argparse
import glob
import os
import struct

import cv2
import numpy as np
import torch

# 0-based prediction index → actual DMS taxonomy class ID (1–56, with gaps)
DMS46_IDS = [
     1,  2,  3,  4,  5,  6,  7,  8,  9, 10,
    11, 12, 13, 15, 16, 17, 18, 19, 20, 21,
    23, 24, 26, 27, 29, 30, 32, 33, 34, 35,
    36, 37, 38, 39, 41, 43, 44, 46, 47, 48,
    49, 50, 51, 52, 53, 56,
]
_DMS_ID_ARRAY = np.array(DMS46_IDS, dtype=np.uint16)

# Per-class BGR colors matching lit.comp label visualization (ID → uint8 BGR)
_LABEL_COLORS_BGR: dict[int, tuple[int, int, int]] = {
     1: (140, 179, 230),  # animal skin - peach
     2: (199, 224, 235),  # bone - ivory
    17: ( 77, 140, 217),  # food - orange-brown
    18: (153, 191, 217),  # fur - tan
    21: ( 51,  77, 102),  # hair - dark brown
    37: (166, 191, 242),  # skin/lips - light peach
     4: (166, 204, 217),  # cardboard - beige
     5: ( 77, 115, 179),  # carpet/rug - rust
    11: (128, 179, 204),  # cork - tan
    13: (153,  64, 115),  # fabric/cloth - purple
    24: ( 51,  89, 140),  # leather - dark brown
    30: (217, 242, 242),  # paper - off-white
    35: ( 51,  51,  51),  # rubber - near-black
    51: ( 89, 153, 191),  # wicker - golden
    52: ( 38,  89, 153),  # wood - brown
    53: ( 51, 140,  89),  # wood, tree - dark green
     3: ( 82, 115, 184),  # brickwork - brick red
     6: (217, 224, 224),  # ceiling tile - light grey
    10: (148, 153, 153),  # concrete - grey
    12: (140, 153, 166),  # engineered stone - warm grey
    36: (158, 209, 224),  # sand - yellow
    41: ( 51,  89, 115),  # soil/mud - dark tan
    43: (115, 128, 140),  # stone, natural - grey-brown
    44: (140, 128, 115),  # stone, polished - blue-grey
    56: ( 64,  64,  64),  # asphalt - dark grey
     7: (191, 217, 230),  # ceramic - cream
    46: (230, 217, 179),  # tile - light cyan
    19: ( 51, 204, 230),  # gemstone - gold
    26: (204, 191, 191),  # metal - silver
    27: (250, 242, 230),  # mirror - near-white
    20: (242, 217, 128),  # glass - cyan
    23: (250, 235, 204),  # ice - pale blue
    33: (217, 230, 166),  # plastic, clear - teal
    48: (230, 128,  51),  # water - deep blue
     8: ( 56,  64,  64),  # chalkboard - dark grey-green
     9: ( 26, 153, 230),  # clutter - orange
    34: (230, 153,  77),  # plastic, non-clear - blue
    47: (217, 204, 242),  # wallpaper - pink
    49: (128, 230, 242),  # wax - yellow
    50: (245, 245, 245),  # whiteboard - near-white
    29: (209, 217, 217),  # paint/plaster - off-white
    32: (204, 153, 179),  # photograph/painting - lavender
    15: ( 13, 115, 255),  # fire - bright orange
    16: ( 51, 179,  51),  # foliage - green
    38: (242, 166, 115),  # sky - light blue
    39: (255, 247, 242),  # snow - near-white
}
_DEFAULT_COLOR_BGR = (128, 128, 128)

_DMS_NAMES: dict[int, str] = {
     1: "Animal skin",          2: "Bone/teeth/horn",      3: "Brickwork",
     4: "Cardboard",            5: "Carpet/rug",            6: "Ceiling tile",
     7: "Ceramic",              8: "Chalkboard",            9: "Clutter",
    10: "Concrete",            11: "Cork",                 12: "Engineered stone",
    13: "Fabric/cloth",        15: "Fire",                 16: "Foliage",
    17: "Food",                18: "Fur",                  19: "Gemstone",
    20: "Glass",               21: "Hair",                 23: "Ice",
    24: "Leather",             26: "Metal",                27: "Mirror",
    29: "Paint/plaster/enamel",30: "Paper",                32: "Photograph/painting",
    33: "Plastic, clear",      34: "Plastic, non-clear",   35: "Rubber/latex",
    36: "Sand",                37: "Skin/lips",            38: "Sky",
    39: "Snow",                41: "Soil/mud",             43: "Stone, natural",
    44: "Stone, polished",     46: "Tile",                 47: "Wallpaper",
    48: "Water",               49: "Wax",                  50: "Whiteboard",
    51: "Wicker",              52: "Wood",                 53: "Wood, tree",
    56: "Asphalt",
}

_DMS_COLOR_NAMES: dict[int, str] = {
     1: "peach",           2: "ivory",          3: "brick red",
     4: "beige",           5: "rust",           6: "light grey",
     7: "cream",           8: "dark grey-green", 9: "orange",
    10: "grey",           11: "tan",            12: "warm grey",
    13: "purple",         15: "bright orange",  16: "green",
    17: "orange-brown",   18: "tan",            19: "gold",
    20: "cyan",           21: "dark brown",     23: "pale blue",
    24: "dark brown",     26: "silver",         27: "near-white",
    29: "off-white",      30: "off-white",      32: "lavender",
    33: "teal",           34: "blue",           35: "near-black",
    36: "yellow",         37: "light peach",    38: "light blue",
    39: "near-white",     41: "dark tan",       43: "grey-brown",
    44: "blue-grey",      46: "light cyan",     47: "pink",
    48: "deep blue",      49: "yellow",         50: "near-white",
    51: "golden",         52: "brown",          53: "dark green",
    56: "dark grey",
}


def _print_legend(seen_ids: set[int]) -> None:
    print("\n── Materials identified ─────────────────────────────────────────")
    for class_id in sorted(seen_ids):
        name  = _DMS_NAMES.get(class_id, f"Unknown ({class_id})")
        color = _DMS_COLOR_NAMES.get(class_id, "grey")
        b, g, r = _LABEL_COLORS_BGR.get(class_id, _DEFAULT_COLOR_BGR)
        print(f"  ID {class_id:2d}  {name:<28}  {color:<16}  rgb({r},{g},{b})")
    print("─────────────────────────────────────────────────────────────────\n")


def _colorize(label_map: np.ndarray) -> np.ndarray:
    """Convert (H, W) uint16 DMS label map to (H, W, 3) uint8 BGR image."""
    h, w = label_map.shape
    out = np.full((h, w, 3), _DEFAULT_COLOR_BGR, dtype=np.uint8)
    for class_id, color in _LABEL_COLORS_BGR.items():
        mask = label_map == class_id
        out[mask] = color
    return out


def _save_mask_bin(path: str, label_map: np.ndarray) -> None:
    """Write (H, W) uint16 label map in AutoLabeler::loadMaskBin format."""
    h, w = label_map.shape
    with open(path, "wb") as f:
        f.write(struct.pack("<II", w, h))
        f.write(label_map.astype(np.uint16).tobytes())


def _infer(model, img_bgr: np.ndarray, device: str, input_scale: float) -> np.ndarray:
    """Run DMS on one BGR image. Returns (H, W) uint16 label map at original resolution."""
    h_orig, w_orig = img_bgr.shape[:2]

    if input_scale != 1.0:
        sw = max(1, int(w_orig * input_scale))
        sh = max(1, int(h_orig * input_scale))
        infer_bgr = cv2.resize(img_bgr, (sw, sh), interpolation=cv2.INTER_LINEAR)
    else:
        infer_bgr = img_bgr

    img_rgb = cv2.cvtColor(infer_bgr, cv2.COLOR_BGR2RGB)
    tensor = torch.from_numpy(img_rgb).permute(2, 0, 1).float().div_(255.0)
    tensor = tensor.unsqueeze(0).to(device)

    with torch.no_grad():
        raw = model(tensor)[0].data.cpu()[0, 0].numpy()

    pred_idx = np.clip(np.round(raw).astype(np.int32), 0, len(DMS46_IDS) - 1)
    label_map = _DMS_ID_ARRAY[pred_idx]

    if label_map.shape != (h_orig, w_orig):
        label_map = cv2.resize(
            label_map.astype(np.float32),
            (w_orig, h_orig),
            interpolation=cv2.INTER_NEAREST,
        ).astype(np.uint16)

    return label_map


def run(args: argparse.Namespace) -> None:
    device = args.device if (args.device == "cuda" and torch.cuda.is_available()) else "cpu"
    scale  = getattr(args, "input_scale", 1.0)

    print(f"Loading DMS model from {args.model} on {device} ...")
    model = torch.jit.load(args.model, map_location=device)
    model.eval()

    seen_ids: set[int] = set()

    # ── single-image test mode ────────────────────────────────────────────────
    if os.path.isfile(args.input):
        img_bgr = cv2.imread(args.input)
        if img_bgr is None:
            print(f"ERROR: could not read {args.input}")
            return

        label_map = _infer(model, img_bgr, device, scale)
        seen_ids.update(int(x) for x in np.unique(label_map))

        vis_path = os.path.splitext(args.input)[0] + "_vis.png"
        cv2.imwrite(vis_path, np.concatenate([img_bgr, _colorize(label_map)], axis=1))
        print(f"  {os.path.basename(args.input)} → {os.path.basename(vis_path)}")
        _print_legend(seen_ids)
        print("Done.")
        return

    # ── batch mode (directory of view_*.bmp) ─────────────────────────────────
    out_dir = args.output or args.input
    os.makedirs(out_dir, exist_ok=True)

    bmp_files = sorted(glob.glob(os.path.join(args.input, "view_*.bmp")))
    if not bmp_files:
        print(f"No view_*.bmp files found in {args.input}")
        return

    for bmp_path in bmp_files:
        basename  = os.path.basename(bmp_path)
        idx       = os.path.splitext(basename)[0][len("view_"):]
        mask_path = os.path.join(out_dir, f"mask_{idx}.bin")
        vis_path  = os.path.join(out_dir, f"mask_{idx}_vis.png")

        img_bgr = cv2.imread(bmp_path)
        if img_bgr is None:
            print(f"  WARNING: could not read {bmp_path}, skipping")
            continue

        label_map = _infer(model, img_bgr, device, scale)
        seen_ids.update(int(x) for x in np.unique(label_map))

        _save_mask_bin(mask_path, label_map)
        cv2.imwrite(vis_path, np.concatenate([img_bgr, _colorize(label_map)], axis=1))
        print(f"  {basename} → {os.path.basename(mask_path)}  {os.path.basename(vis_path)}")

    _print_legend(seen_ids)
    print("Done.")


if __name__ == "__main__":
    _default_model = os.path.join(os.path.dirname(os.path.abspath(__file__)), "DMS46_v1.pt")

    parser = argparse.ArgumentParser(
        description=(
            "DMS material segmentation for ReLightGS.\n"
            "  Single image:  python dms_segment.py --input photo.jpg\n"
            "  Batch (views): python dms_segment.py --input autolabel/views --output autolabel/masks"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--input",  required=True,
                        help="Single image file (jpg/png/bmp) OR directory containing view_*.bmp files")
    parser.add_argument("--output", default=None,
                        help="Output directory for mask_*.bin (batch mode only; defaults to --input dir)")
    parser.add_argument("--model",  default=_default_model, help="Path to DMS46_v1.pt JIT model")
    parser.add_argument("--device", default="cuda",         help="Torch device (cuda or cpu)")
    parser.add_argument("--input-scale", dest="input_scale", type=float, default=1.0,
                        help="Downscale factor before inference (e.g. 0.5 = half res). "
                             "Output is always resized back to original resolution.")
    run(parser.parse_args())

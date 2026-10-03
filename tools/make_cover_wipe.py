"""
make_cover_wipe.py: build the README / website cover GIF (original 3DGS -> relit wipe)
from a viewer --compare-demo capture, plus an optional side-by-side of two relit captures.

  3dgs_viewer.exe data\\garden\\garden.ply --compare-demo cover_compare\\hdr --color-pipeline hdr
  python tools/make_cover_wipe.py cover_compare/hdr cover_compare/hdr/compare_wipe.gif
  python tools/make_cover_wipe.py cover_compare/ldr cover_compare/cover_ldr_vs_hdr.gif \
      --side-by-side cover_compare/hdr --labels "Legacy LDR" "Linear HDR (ours)"
  (--side-by-side takes any number of captures, one panel each)
  python tools/make_cover_wipe.py cover_compare/hdr compare_wipe.gif --schedule-from compare_wipe.gif
  (--schedule-from copies the per-frame divider positions and frame rate of an existing wipe GIF)

The README teaser (compare_wipe.gif) is the last command on a default linear-HDR capture: the
viewer's HDR cover lighting (fill 0.008, spot 3.6; override with --compare-lighting "a,i") was
fitted so it keeps the legacy cover's on-screen brightness.

Wipe layout: 540x338, 10 fps, 70 frames (every 3rd of the 210 captured). By default it holds
on the original, sweeps the divider right-to-left and holds on the relit view.
"""

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageSequence

W, H, N_OUT, STEP, FPS = 540, 338, 70, 3, 10
SWEEP_START, SWEEP_END = 12, 52   # output frames over which the divider travels


def font(size):
    for name in ("segoeui.ttf", "arial.ttf"):
        try:
            return ImageFont.truetype(f"C:/Windows/Fonts/{name}", size)
        except OSError:
            pass
    return ImageFont.load_default()


def label(img, text, right=False):
    d = ImageDraw.Draw(img)
    f = font(14)
    tw = d.textlength(text, font=f)
    x = W - tw - 10 if right else 8
    d.text((x + 1, 9), text, font=f, fill=(0, 0, 0))      # soft shadow for legibility
    d.text((x, 8), text, font=f, fill=(255, 255, 255))


def load(root, sub, i, size=(W, H)):
    return Image.open(Path(root) / sub / f"{i:04d}.png").convert("RGB").resize(size, Image.LANCZOS)


def smooth(t):
    t = min(max(t, 0.0), 1.0)
    return t * t * (3 - 2 * t)


def divider_schedule(gif_path):
    """Per-frame divider x of an existing wipe GIF (W = only the original shows, 0 = only
    the relit view) and its frame rate."""
    gif = Image.open(gif_path)
    frames = [np.asarray(f.convert("RGB")) for f in ImageSequence.Iterator(gif)]
    means = [fr.mean() for fr in frames]
    split = 0.5 * (means[0] + min(means))      # frame 0 shows the original; the darkest is relit
    xs = []
    for fr, m in zip(frames, means):
        # The divider is a thin light line (palette-quantised, so not pure white): a column that is
        # light in nearly every row below the labels and much brighter than the columns beside it.
        mn = fr[30:].min(axis=2).astype(float)
        prof = mn.mean(axis=0)
        ridge = prof - 0.5 * (np.roll(prof, 4) + np.roll(prof, -4))
        cols = np.flatnonzero(((mn > 170).mean(axis=0) > 0.9) & (ridge > 40))
        xs.append(int(cols.min()) if cols.size else (W if m > split else 0))
    return xs, round(1000.0 / gif.info.get("duration", 100))


def wipe_frames(root, out_dir, schedule=None):
    for k in range(len(schedule) if schedule else N_OUT):
        i = k * STEP
        orig, relit = load(root, "orig", i), load(root, "relit", i)
        # Label each side before compositing so a label only shows where its side is visible.
        label(orig, "Original 3DGS")
        label(relit, "ReLightGS (ours)", right=True)
        if schedule:
            x = schedule[k]
        else:
            x = int(round(W * (1.0 - smooth((k - SWEEP_START) / (SWEEP_END - SWEEP_START)))))
        frame = relit.copy()
        if x > 0:
            frame.paste(orig.crop((0, 0, x, H)), (0, 0))
        if 0 < x < W:
            ImageDraw.Draw(frame).line([(x, 0), (x, H)], fill=(255, 255, 255), width=2)
        frame.save(out_dir / f"{k:04d}.png")


def side_by_side_frames(roots, labels, out_dir):
    gap = 4
    for k in range(N_OUT):
        i = k * STEP
        frame = Image.new("RGB", (len(roots) * W + (len(roots) - 1) * gap, H), (255, 255, 255))
        for n, (root, text) in enumerate(zip(roots, labels)):
            view = load(root, "relit", i)
            label(view, text)
            frame.paste(view, (n * (W + gap), 0))
        frame.save(out_dir / f"{k:04d}.png")


def encode_gif(frames_dir, out_path, fps=FPS):
    pal = "split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=4"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-framerate", str(fps), "-i", str(frames_dir / "%04d.png"),
                    "-filter_complex", pal, "-loop", "0", str(out_path)], check=True)


def main():
    ap = argparse.ArgumentParser(description="Build the cover wipe GIF from a --compare-demo capture")
    ap.add_argument("capture", help="--compare-demo output dir (holds orig/ and relit/)")
    ap.add_argument("out", help="output .gif")
    ap.add_argument("--side-by-side", nargs="+", metavar="CAPTURE",
                    help="instead of a wipe, put the relit views of CAPTURE and these captures side by side")
    ap.add_argument("--labels", nargs="+", help="one label per panel for --side-by-side")
    ap.add_argument("--schedule-from", metavar="GIF",
                    help="copy the per-frame divider positions and frame rate of this existing wipe GIF")
    args = ap.parse_args()

    # Read the schedule first: the output may overwrite the GIF it comes from.
    schedule, fps = divider_schedule(args.schedule_from) if args.schedule_from else (None, FPS)
    tmp = Path(tempfile.mkdtemp(prefix="cover_"))
    try:
        if args.side_by_side:
            roots = [args.capture] + args.side_by_side
            labels = args.labels or [Path(r).name for r in roots]
            if len(labels) != len(roots):
                ap.error(f"--labels needs {len(roots)} entries")
            side_by_side_frames(roots, labels, tmp)
        else:
            wipe_frames(args.capture, tmp, schedule)
        encode_gif(tmp, Path(args.out), fps)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()

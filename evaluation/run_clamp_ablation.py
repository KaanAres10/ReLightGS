"""Validation-only comparison of per-Gaussian HDR upper clamping.

Run from any directory with a Python environment providing torch, lpips and PIL:
    python evaluation/run_clamp_ablation.py

Uses the existing GSIR-compatible val evaluator, not GS-IR's own scripts.
The final albedo clamp is retained; normals are not evaluated. No method setting
is selected or changed by this runner. Existing canonical results are untouched.
"""

import argparse
from datetime import datetime, timezone
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image


REPO = Path(__file__).resolve().parents[1]
SCENES = ("lego", "armadillo", "ficus", "hotdog")
ENVS = ("bridge", "city", "fireplace", "forest", "night")
VARIANTS = {"cap_on": 1, "cap_off": 0}
METRICS = ("PSNR", "SSIM", "LPIPS")
NAMES = {f"r_{i}.png" for i in range(10)}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(4 * 1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    temporary.replace(path)


def image_hashes(directory):
    if not directory.is_dir() or {p.name for p in directory.iterdir()} != NAMES:
        raise RuntimeError(f"Expected exactly r_0.png ... r_9.png: {directory}")
    result = {}
    for name in sorted(NAMES):
        path = directory / name
        with Image.open(path) as image:
            if image.size != (800, 800):
                raise RuntimeError(f"Expected 800x800, found {image.size}: {path}")
            image.load()
        result[name] = sha256(path)
    return result


def validate_metrics(metrics):
    if metrics.get("n_frames") != 10 or metrics.get("skipped") != 0:
        raise RuntimeError(f"Expected 10 scored frames and 0 skipped: {metrics}")
    for key in METRICS:
        value = metrics.get(key)
        if not isinstance(value, (int, float)) or not math.isfinite(value):
            raise RuntimeError(f"Missing/non-finite {key}: {metrics}")


def prune_new_sidecars(root, variant, scene, env):
    # Called only immediately after this invocation has rendered the job.
    for kind in ("relight_white_bg", "relight_sky"):
        target = root / variant / scene / kind / env
        if not target.exists():
            continue
        expected = Path(variant) / scene / kind / env
        resolved = target.resolve()
        if resolved == root or not resolved.is_relative_to(root) or resolved.relative_to(root) != expected:
            raise RuntimeError(f"Refusing to prune unexpected resolved path: {resolved}")
        # Reject any reparse/symlink targets before recursive deletion.
        for item in (target, *target.rglob("*")):
            if item.is_symlink() or getattr(item, "is_junction", lambda: False)():
                raise RuntimeError(f"Refusing to prune link/junction: {item}")
        shutil.rmtree(resolved)


def check_parity(root, images):
    original = root / "before_build" / "lego" / "relight" / "bridge"
    if not original.exists():
        return {"checked": False, "reason": "No before_build/lego/relight/bridge reference"}
    hashes = image_hashes(original)
    for name in sorted(NAMES):
        with Image.open(original / name) as old, Image.open(images / name) as new:
            if old.mode != new.mode or old.tobytes() != new.tobytes():
                raise RuntimeError(f"Baseline pixel parity failed for lego/bridge/{name}")
    return {"checked": True, "pixel_identical": True, "n_frames": 10,
            "reference_image_sha256": hashes}


def provenance(exe, base_path, presets, root):
    assets = {}
    for scene in SCENES:
        transforms = REPO / "datasets" / "TensoIR" / scene / "transforms_val.json"
        frames = read_json(transforms)["frames"]
        if len(frames) != 10 or [f["file_path"] for f in frames] != [f"./val_{i:03d}/rgba" for i in range(10)]:
            raise RuntimeError(f"Unexpected validation views: {transforms}")
        assets[str(transforms.relative_to(REPO))] = {"sha256": sha256(transforms)}
        for path in (REPO / "data" / scene / f"{scene}.ply",
                     REPO / "data" / scene / f"{scene}.ply.labels.raw.bin"):
            stat = path.stat()
            assets[str(path.relative_to(REPO))] = {"bytes": stat.st_size, "mtime_ns": stat.st_mtime_ns}
        for env in ENVS:
            for i in range(10):
                path = REPO / "datasets" / "TensoIR" / scene / f"val_{i:03d}" / f"rgba_{env}.png"
                stat = path.stat()  # Require real val GT; never use the evaluator's flat-test fallback.
                with Image.open(path) as image:
                    if image.size != (800, 800):
                        raise RuntimeError(f"Expected 800x800 validation GT: {path} ({image.size})")
                assets[str(path.relative_to(REPO))] = {"bytes": stat.st_size, "mtime_ns": stat.st_mtime_ns}
    for env in ENVS:
        path = REPO / "datasets" / "TensoIR" / "high_res_envmaps_2k" / f"{env}.hdr"
        assets[str(path.relative_to(REPO))] = {"sha256": sha256(path)}
    sources = [REPO / "apps" / "viewer" / "main.cpp", Path(__file__).resolve(),
               REPO / "evaluation" / "evaluate.py"]
    sources.extend(p for p in (REPO / "src").rglob("*")
                   if p.is_file() and p.suffix in (".cpp", ".h", ".comp", ".glsl"))
    before = root / "before_build" / "lego" / "relight" / "bridge"
    return {"schema": 1, "executable": str(exe), "executable_sha256": sha256(exe),
            "base_preset": str(base_path), "base_preset_sha256": sha256(base_path),
            "base_preset_contents": read_json(base_path), "presets": presets,
            "source_sha256": {str(p.relative_to(REPO)): sha256(p) for p in sorted(set(sources))},
            "assets": assets, "before_build_image_sha256": image_hashes(before) if before.exists() else None,
            "settings": {"split": "val", "scenes": SCENES, "environments": ENVS,
                         "views_per_scene": 10, "width": 800, "height": 800,
                         "materials": "labels", "metric_evaluator": "evaluation.evaluate.eval_relight (GSIR-compatible val evaluator)",
                         "final_albedo_clamp_retained": True, "normals_evaluated": False,
                         "delta_convention": "cap_off minus cap_on"}}


def mean_metrics(rows):
    return {key: sum(row[key] for row in rows) / len(rows) for key in METRICS}


def summarize(root, manifest):
    pairs = []
    for scene in SCENES:
        for env in ENVS:
            on = manifest["jobs"][f"cap_on/{scene}/{env}"]["metrics"]
            off = manifest["jobs"][f"cap_off/{scene}/{env}"]["metrics"]
            pairs.append({"scene": scene, "environment": env, "cap_on": on, "cap_off": off,
                          "delta": {key: off[key] - on[key] for key in METRICS}})

    def aggregate(rows):
        on = mean_metrics([row["cap_on"] for row in rows])
        off = mean_metrics([row["cap_off"] for row in rows])
        return {"n_pairs": len(rows), "n_frames_per_variant": len(rows) * 10,
                "cap_on": on, "cap_off": off, "delta": {key: off[key] - on[key] for key in METRICS}}

    summary = {"split": "val", "settings": manifest["provenance"]["settings"],
               "baseline_parity": manifest["baseline_parity"], "overall": aggregate(pairs),
               "per_scene": {scene: aggregate([r for r in pairs if r["scene"] == scene]) for scene in SCENES},
               "per_environment": {env: aggregate([r for r in pairs if r["environment"] == env]) for env in ENVS},
               "pairs": pairs, "manifest": "manifest.json"}
    write_json(root / "summary.json", summary)
    lines = ["# Per-Gaussian upper-clamp validation ablation", "",
             "Four scenes × five environments × ten held-out validation views, at 800×800.",
             "All SH bands (mask 15), exposure 1.0, semantic materials. Only `hdr_gaussian_upper_clamp` changes.",
             "Scored with the existing GSIR-compatible val evaluator (`evaluate.eval_relight`, split `val`), not GS-IR's own scripts.",
             "The final albedo clamp remains enabled. Normals were not evaluated. Test results and the paper are unchanged.",
             "Deltas are cap off minus cap on: positive PSNR/SSIM and negative LPIPS favor cap off.",
             "Means give equal weight to each scene/environment pair (all contain ten frames).", "",
             "Baseline rebuilt-vs-original pixel parity: " +
             ("passed on all ten lego/bridge views." if manifest["baseline_parity"]["checked"] else "not checked; reference unavailable."), ""]

    def table(title, rows):
        lines.extend([f"## {title}", "", "| Group | PSNR on | PSNR off | Δ PSNR | SSIM on | SSIM off | Δ SSIM | LPIPS on | LPIPS off | Δ LPIPS |",
                      "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"])
        for name, row in rows:
            values = []
            for key in METRICS:
                digits = 4
                values.extend([f"{row['cap_on'][key]:.{digits}f}", f"{row['cap_off'][key]:.{digits}f}",
                               f"{row['delta'][key]:+.{digits}f}"])
            lines.append("| " + " | ".join([name, *values]) + " |")
        lines.append("")

    table("Overall", [("All 200 views", summary["overall"])])
    table("Per scene", summary["per_scene"].items())
    table("Per environment", summary["per_environment"].items())
    table("Per scene and environment", [(f"{r['scene']} / {r['environment']}", r) for r in pairs])
    lines.append("Full presets, source/executable hashes, asset provenance, commands, rendered-image hashes and metric hashes are in `manifest.json`.")
    if manifest.get("runner_history"):
        lines.append("The runner was updated to score remaining groups in fresh subprocesses to release memory. Previously completed metrics were retained; evaluator code and metric definitions were unchanged. The update and existing job keys are recorded in `runner_history` in the manifest.")
    (root / "comparison.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=REPO / "build/Release/apps/viewer/Release/3dgs_viewer.exe")
    parser.add_argument("--out-root", type=Path, default=REPO / "evaluation_sweep/hdr_gaussian_upper_clamp")
    parser.add_argument("--resume-runner-update", action="store_true",
                        help="Allow only this runner's source hash to change on resume; record the update.")
    args = parser.parse_args()
    exe, root = args.exe.resolve(), args.out_root.resolve()
    if not exe.is_file():
        raise RuntimeError(f"Viewer executable missing: {exe}")
    root.mkdir(parents=True, exist_ok=True)
    base_path = REPO / "evaluation/lego_eval_preset_labels_hdr.json"
    base = read_json(base_path)
    presets = {name: {**base, "sh_degrees_mask": 15, "exposure": 1.0,
                      "hdr_gaussian_upper_clamp": cap} for name, cap in VARIANTS.items()}
    # Round-trip to normalize tuples for exact equality on resume.
    expected = json.loads(json.dumps(provenance(exe, base_path, presets, root)))
    manifest_path = root / "manifest.json"
    if manifest_path.exists():
        manifest = read_json(manifest_path)
        if manifest.get("provenance") != expected:
            old = json.loads(json.dumps(manifest.get("provenance")))
            new = json.loads(json.dumps(expected))
            runner_key = str(Path(__file__).resolve().relative_to(REPO))
            old_hash = old["source_sha256"].pop(runner_key)
            new_hash = new["source_sha256"].pop(runner_key)
            if not args.resume_runner_update or old != new:
                raise RuntimeError("Resume provenance mismatch (executable, source, full preset or inputs changed). Use a new output root. --resume-runner-update permits only the runner hash to change.")
            manifest.setdefault("runner_history", []).append({
                "updated_utc": datetime.now(timezone.utc).isoformat(),
                "source": runner_key, "old_sha256": old_hash, "new_sha256": new_hash,
                "existing_job_keys": sorted(manifest["jobs"]),
                "reason": "Score remaining groups with unchanged evaluate.py in fresh subprocesses to release memory."})
            manifest["provenance"] = expected
            write_json(manifest_path, manifest)
    else:
        for name in (*VARIANTS, "presets", "summary.json", "comparison.md"):
            if (root / name).exists():
                raise RuntimeError(f"Refusing to reuse existing output without a matching manifest: {root / name}")
        manifest = {"created_utc": datetime.now(timezone.utc).isoformat(), "provenance": expected, "jobs": {}}
        write_json(manifest_path, manifest)
    for variant, preset in presets.items():
        path = root / "presets" / f"{variant}.json"
        if path.exists():
            if read_json(path) != preset:
                raise RuntimeError(f"Saved preset differs from manifest: {path}")
        else:
            write_json(path, preset)

    print("Scoring uses the unchanged GSIR-compatible val evaluator in a fresh subprocess per group.", flush=True)

    for variant in VARIANTS:
        for scene in SCENES:
            for env in ENVS:
                key = f"{variant}/{scene}/{env}"
                print(f"[{len(manifest['jobs'])}/40 saved jobs] {key}", flush=True)
                scene_out = root / variant / scene
                images = scene_out / "relight" / env
                metrics_path = scene_out / f"metrics_relight_{env}.json"
                record = manifest["jobs"].get(key)
                if record is not None:
                    if image_hashes(images) != record["image_sha256"]:
                        raise RuntimeError(f"Rendered images changed since manifest: {key}")
                else:
                    for directory in ("relight", "relight_white_bg", "relight_sky"):
                        if (scene_out / directory / env).exists():
                            raise RuntimeError(f"Untracked/partial renders exist for {key}; use a new output root.")
                    if metrics_path.exists():
                        raise RuntimeError(f"Untracked metrics exist: {metrics_path}")
                    if shutil.disk_usage(root).free < 1024 ** 3:
                        raise RuntimeError("Less than 1 GiB free; stopped before rendering.")
                    command = [str(exe), str(REPO / "data" / scene / f"{scene}.ply"),
                               "--eval-json", str(REPO / "datasets/TensoIR" / scene / "transforms_val.json"),
                               "--eval-envmap", str(REPO / "datasets/TensoIR/high_res_envmaps_2k" / f"{env}.hdr"),
                               "--eval-mode", "relight", "--eval-preset", str(root / "presets" / f"{variant}.json"),
                               "--eval-out", str(root / variant), "--eval-width", "800", "--eval-height", "800"]
                    log = root / "logs" / variant / f"{scene}_{env}_render.log"
                    log.parent.mkdir(parents=True, exist_ok=True)
                    with log.open("w", encoding="utf-8") as stream:
                        subprocess.run(command, cwd=REPO, stdout=stream, stderr=subprocess.STDOUT,
                                       check=True, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                    record = {"command": command, "image_sha256": image_hashes(images)}
                    manifest["jobs"][key] = record
                    write_json(manifest_path, manifest)
                    prune_new_sidecars(root, variant, scene, env)
                if key == "cap_on/lego/bridge":
                    manifest["baseline_parity"] = check_parity(root, images)
                    write_json(manifest_path, manifest)
                    print("  Original-baseline pixel parity: " +
                          ("10/10 identical" if manifest["baseline_parity"]["checked"] else "reference unavailable"), flush=True)
                if "metrics" in record:
                    metrics = read_json(metrics_path)
                    if metrics != record["metrics"] or sha256(metrics_path) != record["metrics_sha256"]:
                        raise RuntimeError(f"Saved metrics differ from manifest: {key}")
                    validate_metrics(metrics)
                    print(f"  Resumed: {metrics}", flush=True)
                    continue
                if metrics_path.exists():
                    raise RuntimeError(f"Untracked metrics exist: {metrics_path}")
                log = root / "logs" / variant / f"{scene}_{env}_score.log"
                log.parent.mkdir(parents=True, exist_ok=True)
                score_command = [sys.executable, str(REPO / "evaluation/evaluate.py"),
                                 "--renders", str(images), "--gt-dir", str(REPO / "datasets/TensoIR" / scene),
                                 "--mode", "relight", "--scene", scene, "--envmap", env,
                                 "--split", "val", "--out-root", str(root / variant)]
                with log.open("w", encoding="utf-8") as stream:
                    subprocess.run(score_command, cwd=REPO, stdout=stream, stderr=subprocess.STDOUT,
                                   check=True, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                metrics = read_json(metrics_path)
                validate_metrics(metrics)
                record.update(metrics=metrics, metrics_sha256=sha256(metrics_path), score_command=score_command)
                write_json(manifest_path, manifest)
                print(f"  Scored: {metrics}", flush=True)
    summary = summarize(root, manifest)
    print(json.dumps(summary["overall"], indent=2), flush=True)
    print(f"Saved comparison: {root / 'comparison.md'}", flush=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"ERROR: {error}", file=sys.stderr, flush=True)
        sys.exit(1)

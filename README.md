# ReLightGS: Relighting Existing 3D Gaussian Splatting Scenes Without Retraining

<p align="center">
  Kaan Altıntaş &nbsp;&middot;&nbsp; Responsible Professor: Michael Weinmann
</p>
<p align="center">
  Delft University of Technology
</p>

<p align="center">
  <a href="https://kaanares10.github.io/ReLightGS"><b>Project Page</b></a> &nbsp;&middot;&nbsp;
  <a href="https://resolver.tudelft.nl/uuid:705cb2c6-0397-46eb-aa17-c985bbc876c6"><b>Paper</b></a> &nbsp;&middot;&nbsp;
  <a href="https://kaanares10.github.io/images/relightgs/full_demo.webm"><b>Video</b></a>
</p>

<p align="center">
  <img src="compare_wipe.gif" width="85%" alt="ReLightGS: original vs. relit comparison"/>
</p>

---

## Abstract

3D Gaussian Splatting (3DGS) enables high-quality real-time novel-view synthesis,
but standard trained Gaussian scenes provide little control over illumination.
Their learned appearance entangles lighting and material appearance, making
existing scenes difficult to relight without the original training images or
additional optimization.

We propose ReLightGS, a deferred relighting pipeline for already trained 3DGS
scenes that operates directly on fixed exported Gaussian models, without access to
the images used to train them and without further retraining. The method
constructs a Gaussian G-buffer, reconstructs approximate depth and normals,
assigns PBR material parameters from lifted material labels, and computes
illumination with approximate visibility and occlusion. Using pretrained vanilla
3DGS scenes from the TensoIR Synthetic dataset as input, we evaluate our method
under multiple HDR environment maps and compare the results with inverse-rendering
baselines. Our evaluation demonstrates that our approach allows plausible
relighting without retraining, although baked illumination and approximate
geometry remain limitations.

---

## Table of contents

- [Installation](#installation)
- [Dataset](#dataset)
- [Running the interactive viewer](#running-the-interactive-viewer)
- [Material segmentation](#material-segmentation)
- [Reproducing the evaluation results](#reproducing-the-evaluation-results)
- [Command-line reference](#command-line-reference)
- [Troubleshooting](#troubleshooting)
- [Acknowledgements](#acknowledgements)

---

## Installation

### Prerequisites

| Component | Requirement |
|-----------|-------------|
| **Vulkan SDK** | >= 1.3 |
| **C++ compiler** | MSVC with C++20 (Visual Studio 2022 or newer) |
| **CMake** | >= 3.24 |
| **Python** | >= 3.10 (optional, for evaluation / segmentation) |

### Quick setup

From a PowerShell prompt, `setup.ps1` installs every requirement above, sets up
the Python venv, and builds the Release executable:

```powershell
# Clone the repo.
git clone https://github.com/KaanAres10/ReLightGS.git
cd ReLightGS

# Install tools and Python venv, then build (Release).
# Bypass lets the script run without changing system policy.
powershell -ExecutionPolicy Bypass -File .\setup.ps1

# Optional: download pretrained scenes and the DMS material model.
.\fetch_assets.ps1 -What scenes,dms

# Run the viewer on a scene.
.\build\Release\apps\viewer\Release\3dgs_viewer.exe data\garden\garden.ply
```

Re-running `setup.ps1` is safe - it skips anything already installed, so after
reopening the terminal you can run it again to finish the remaining steps.

Flags:

- `-SkipInstall` - skip the tool install (use when the toolchain is already installed)
- `-SkipBuild` - skip the CMake configure and build step
- `-NoPython` - skip creating the Python venv

### Manual setup

If you didn't use `setup.ps1`, clone the repo, install the
[prerequisites](#prerequisites), then configure and build with CMake:

```powershell
git clone https://github.com/KaanAres10/ReLightGS.git
cd ReLightGS

# Install the prerequisites first (Vulkan SDK, VS C++ toolchain, CMake) - see the table above.
cmake -S . -B build\Release -A x64   # auto-selects the newest installed Visual Studio
cmake --build build\Release --config Release --target 3dgs_viewer
```

The executable lands at:

```text
build\Release\apps\viewer\Release\3dgs_viewer.exe
```

> The build needs **Visual Studio 2022 or newer** (or the Build Tools) with the
> **"Desktop development with C++"** workload; CMake auto-selects the newest
> installed VS. A *"No CMAKE_CXX_COMPILER could be found"* error means that
> workload is missing.

### Building in VS Code

The repo ships a `.vscode` config for the **CMake Tools** extension:

1. Open the repo folder in VS Code (install **CMake Tools** if prompted).
2. Pick the **Release** variant when CMake Tools asks for a configuration.
3. Run **CMake: Build** (default target `3dgs_viewer`), or press **F5** to build
   and launch (the "3DGS Viewer" debug config).

---

## Dataset

### Scenes (`.ply`)

ReLightGS loads standard trained 3DGS `.ply` files (the
[original INRIA 3DGS](https://github.com/graphdeco-inria/gaussian-splatting)
format: position, scale, opacity, rotation, degree-3 SH).

- **[Our pretrained scenes](https://doi.org/10.5281/zenodo.20517483) (easiest)** - `.\fetch_assets.ps1 -What scenes`
  downloads 7 ready-to-render scenes (`lego`, `armadillo`, `ficus`, `hotdog`,
  `garden`, `bike`, `kitchen`) into `data\<scene>\`. Add `-Scenes lego,garden`
  for a subset.
- **Official 3DGS models** - pretrained `.ply` for the Mip-NeRF 360 scenes from
  the [3DGS release](https://github.com/graphdeco-inria/gaussian-splatting);
  place at `data\<scene>\<scene>.ply`. (The renderer loads any vanilla 3DGS
  `.ply`.)
- **Train your own** with any 3D Gaussian Splatting implementation; the exported
  `.ply` has to match the standard format above.

### Environment maps

HDR maps (`bridge`, `city`, `fireplace`, `forest`, `night`) from the TensoIR
[environment-map archive](https://drive.google.com/file/d/10WLc4zk2idf4xGb6nPL43OXTTHvAXSR3/view?usp=share_link).

### Evaluation ground truth

TensoIR-Synthetic GT (images and `transforms_test.json` for `lego`, `armadillo`,
`ficus`, `hotdog`) from [TensoIR's Zenodo record](https://zenodo.org/records/7880113);
see the [TensoIR repo](https://github.com/Haian-Jin/TensoIR) for more details.

### On-disk layout

```text
data\<scene>\
  <scene>.ply                 # trained Gaussians (fetch_assets.ps1 -What scenes)
  <scene>.ply.labels.raw.bin  # per-Gaussian material cache (shipped / generated)

datasets\TensoIR\                 # evaluation only
  <scene>\transforms_test.json    # GT test images sit alongside
  high_res_envmaps_2k\*.hdr       # relighting HDRs
  high_res_envmaps_1k\*.hdr       # also used by run_eval_all.ps1
```

---

## Running the interactive viewer

```powershell
.\build\Release\apps\viewer\Release\3dgs_viewer.exe data\garden\garden.ply
```

Useful flags (full list in [Command-line reference](#command-line-reference)):

```powershell
# Pick a GPU by index, force immediate present mode, set a window size:
3dgs_viewer.exe data\garden\garden.ply -d 0 -i -w 1920 --height 1080
```

### Controls

The viewer has two camera modes (toggle in the GUI; **Esc** always returns to
Orbit):

**Orbit mode (default)**
- **Left-drag** - orbit around the target
- **Right-drag** - pan the target
- **Scroll** - zoom (dolly) in/out

**Free-fly / FPS mode**
- **Mouse** - look around (cursor is captured)
- **W A S D** - move; **Space** - up; **Left-Shift** - down
- **Esc** - exit FPS mode

**Keys:** `T` / `R` toggle the transform / rotation gizmos.

### GUI panels

> **For full details on the GUI, see [GUI.md](GUI.md).**

The ImGui side panel exposes the full pipeline live:

- **Visualization** - switch the framebuffer between final lit output, depth,
  normals, materials/labels, shadow, and SSAO.
- **Light** - point-light position/colour/intensity.
- **Env Map / IBL** - load an `.hdr`, set intensity and rotation.
- **Ambient / Shadow / Screen-Space AO** - tone/exposure, shadow-map params,
  SSAO radius/bias/strength.
- **Performance** - frame timing plots (ImPlot).

---

## Material segmentation

If you want your model to have material estimation, run this **optional** step as
it can provide better relighting. Our pretrained scenes already include it.

Uses the `tools\DMS46_v1.pt` model (Apple
[`ml-dms-dataset`](https://github.com/apple/ml-dms-dataset)) - fetch it with
`.\fetch_assets.ps1 -What dms` - plus `opencv`, `torch` (the optional extras in
[`environment.yml`](environment.yml)). A CUDA GPU is strongly recommended.

In the viewer:

1. Open the scene and **center / focus it** in view - this starts as the first viewpoint.
2. Pick the number of viewpoints - more views cover more of the scene.
3. Click **Auto Label Scene**.

This renders the views, segments each with `tools\dms_segment.py`, and lifts the
per-Gaussian labels into `data\<scene>\<scene>.ply.labels.raw.bin`.

---

## Reproducing the evaluation results

The quantitative results (Relighting **PSNR / SSIM / LPIPS** and Normal **MAE**)
follow the GS-IR (CVPR 2024) protocol on the four TensoIR-Synthetic scenes under
five environment maps (`bridge`, `city`, `fireplace`, `forest`, `night`).

### 1. Get the dataset

Download the **TensoIR-Synthetic** dataset and environment maps, then extract under
`datasets\TensoIR\`. You also need the matching trained 3DGS models at
`data\<scene>\<scene>.ply` (see [Dataset](#dataset)).

`.\fetch_assets.ps1 -What tensoir` opens the two download pages and prints the
expected `datasets\TensoIR\` layout; the files themselves are downloaded manually.

### 2. Install the Python eval deps

`setup.ps1` already created `.venv` with `numpy` and `pillow`. For the LPIPS
metric (optional, needs PyTorch):

```powershell
.\.venv\Scripts\python -m pip install torch lpips
```

**Conda alternative.** Instead of the venv, create the environment from the
provided [`environment.yml`](environment.yml) (you only need one of the two):

```powershell
conda env create --file environment.yml
conda activate relightgs
```

With the conda env active (`conda activate relightgs`), the eval scripts use its
`python` automatically.

### 3. Run

```powershell
# Single scene (lego), default material preset:
.\run_eval.ps1

# lego with alternative material assignment:
.\run_eval.ps1 -Preset evaluation\lego_eval_preset_uniform.json
.\run_eval.ps1 -Preset evaluation\lego_eval_preset_labels.json

# All four scenes, full GS-IR protocol, then aggregate summary:
.\run_eval_all.ps1
```

Each script renders the normal pass once and a relight pass per environment map
(headless, via `--eval-json`), then calls
[`evaluation/evaluate.py`](evaluation/evaluate.py) for metrics and
[`evaluation/aggregate.py`](evaluation/aggregate.py) for the final table.
Per-scene renders and scores are written under `evaluation\<scene>\`.

> `run_eval_all.ps1` uses the repo's `.venv` Python automatically (or `python`
> on PATH if there's no venv).

### 4. Colour pipeline comparison (legacy LDR vs linear HDR)

The viewer has two colour pipelines (preset key `color_pipeline`). **Linear HDR**
(the default and the paper's method) decodes each Gaussian's colour to linear
before blending, keeps the environment in linear HDR, shades and composites in
linear space, and applies exposure, clipping and sRGB encoding once at the end.
**Legacy LDR** tonemaps the environment per texel before IBL and uses the Gaussian
colour as is; presets saved without a `color_pipeline` key load in this mode, so
older presets render as before. Each variant renders to its own output root, so
the canonical `evaluation\` results are never overwritten.

The linear-HDR presets use exposure 1.0 with the environment map in its native
units, so no brightness parameter is tuned.

Materials follow the glTF metallic-roughness convention: the decoded Gaussian
colour is the diffuse reflectance, and the semantic labels set specular,
roughness and metallic. Three preset switches control this in linear HDR:

| Key | Method | Meaning |
|---|---|---|
| `hdr_diffuse_weight` | 0 | 1 = also scale the colour by the label's diffuse weight (previous method, `*_hdr_weighted.json`) |
| `hdr_measured_f0` | 0 | 1 = dielectric F0 from measured values per label (0.04; water/ice/snow 0.02; gemstone 0.08). Lowered val PSNR, so off |
| `hdr_diffuse_transmission` | 0 | 1 = thin-surface diffuse transmission (`KHR_materials_diffuse_transmission`) for foliage, factor 0.5 (`*_hdr_transmission.json`). Neutral on TensoIR test and darkened dense foliage on real scenes, so off |

Eval presets also accept `sh_degrees_mask` (bits 0-3 = SH bands L0-L3, default all).
Keeping only band 0 (dropping the view-dependent colour) lowered val PSNR
(26.54 vs 26.57), so the method keeps all bands.

The viewer's `--snapshot <file.png>` renders one frame of a scene or preset PNG
and exits; `--color-pipeline hdr|ldr` and `--diffuse-transmission on|off`
override the loaded settings.

```powershell
# Test-split evaluation with GS-IR's own scripts, one root per configuration
# (-Prune drops the unscored render copies; a full run otherwise needs ~28 GB):
.\run_gsir_eval_labels.ps1  -Preset evaluation\lego_eval_preset_labels_hdr.json  -OutRoot evaluation_hdr_labels  -Prune
.\run_gsir_eval_uniform.ps1 -Preset evaluation\lego_eval_preset_uniform_hdr.json -OutRoot evaluation_hdr_uniform -Prune
python evaluation\aggregate.py --root evaluation_hdr_labels
```

Relight orbit GIFs/MP4s for the four scenes (sky background by default) are built
from such renders with `.\make_relight_gifs.ps1 -Root <render root> -Env city`.

Calibration ablation: `run_exposure_sweep.ps1 -Mode hdr` selects one global exposure
on the held-out val split (never on test), which gives 1.5 and the
`*_hdr_valexp.json` presets (made with the label diffuse weight on). `-Mode ldr`
runs the same check for the legacy intensity (x5). `-Override @{key=value}` adds
preset keys for val-only A/B tests of the switches above.

---

## Command-line reference

`3dgs_viewer.exe [flags] <scene.ply>`

| Flag | Description |
|------|-------------|
| `-h`, `--help` | Show help. |
| `-v`, `--verbose` | Verbose (debug) logging. |
| `--validation` | Enable Vulkan validation layers. |
| `-d`, `--device <n>` | Select physical GPU by index. |
| `-i`, `--immediate-swapchain` | Use `VK_PRESENT_MODE_IMMEDIATE_KHR` (uncapped). |
| `-w`, `--width <px>` / `--height <px>` | Window size (default 1600×1000). |
| `--no-gui` | Disable the ImGui UI. |
| `--eval-json <path>` | Headless batch eval over a `transforms_test.json`. |
| `--eval-envmap <path.hdr>` | Environment map for the relight eval pass. |
| `--eval-mode <relight,normal>` | Which eval pass(es) to run. |
| `--eval-width` / `--eval-height` | Eval render resolution (default 800). |
| `--eval-preset <preset.json/png>` | Apply render settings (iso-depth, filter, env intensity/rotation, AO, colour pipeline) without changing scene/camera/envmap. |
| `--eval-out <dir>` | Output root for eval renders, `<dir>\<scene>\...` (default `evaluation`). |

Environment variables (prefix `VKGS_`): `VKGS_VALIDATION_LAYERS`,
`VKGS_PHYSICAL_DEVICE`, `VKGS_IMMEDIATE_SWAPCHAIN`.

---

## Troubleshooting

- **`glslangValidator` / Vulkan not found during CMake configure.** The Vulkan
  SDK was installed but the terminal predates it. Close and reopen the terminal
  (so `VULKAN_SDK` / PATH are set), then re-run `setup.ps1 -SkipInstall`.
- **CMake can't find a C++ compiler.** Install the Visual Studio 2022 **C++**
  workload (`setup.ps1` does this) and reopen the terminal.
- **Viewer exits immediately / black window.** Update your GPU drivers; try
  `--validation -v` to surface Vulkan errors; pick a different GPU with `-d`.
- **`File does not exist: ….ply`.** The scene isn't committed - supply a trained
  `.ply` (see [Dataset](#dataset)).
- **Eval script: "transforms_test.json not found".** Download/extract the
  TensoIR dataset under `datasets\TensoIR\<scene>\`.
- **LPIPS skipped.** Install `torch` and `lpips` into the venv (CPU works; GPU is
  faster).

---

## Acknowledgements

The renderer was built on [3DGS.cpp](https://github.com/shg8/3DGS.cpp), a Vulkan
3D Gaussian Splatting viewer - thanks for this great project!

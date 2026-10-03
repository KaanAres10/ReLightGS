# Interactive Viewer Guide

This is a tour of the ReLightGS viewer, what each panel and control does, and
how to take a trained 3D Gaussian Splatting scene from its baked, fixed-lighting
look to a freshly relit result. Everything happens live, in one window, with no
retraining.

> This document is about **using the GUI**. For installation, datasets and
> evaluation, see the main [README](README.md).

<p align="center">
  <img src="docs/gui/01-overview.png" width="100%" alt="ReLightGS viewer, a scene loaded with the control panel docked on the right"/>
  <br/><em>The ReLightGS viewer: 3D viewport with the world grid + colored axes on the left, the
  control panel docked on the right, and the orientation cube in the bottom-left corner.</em>
</p>

---

## Table of contents

- [Launching the viewer](#launching-the-viewer)
- [The pipeline at a glance](#the-pipeline-at-a-glance)
- [Walkthrough](#walkthrough)
- [Camera & navigation](#camera--navigation)
- [Viewport overlays](#viewport-overlays)
- [Panel reference (top → bottom)](#panel-reference-top--bottom)
  - [1. Scene](#1-scene)
  - [2. Capture](#2-capture)
  - [3. Material Test](#3-material-test)
  - [4. Performance](#4-performance)
  - [5. Camera](#5-camera)
  - [6. Scene Transform](#6-scene-transform)
  - [7. Camera Controls](#7-camera-controls)
  - [8. Visualization](#8-visualization)
  - [9. Light](#9-light)
  - [10. Ambient](#10-ambient)
  - [11. Environment Map / IBL](#11-environment-map--ibl)
  - [12. Shadow](#12-shadow)
  - [13. Screen-Space AO](#13-screen-space-ao)
  - [14. Menu bar](#14-menu-bar)
- [Tips](#tips)

The interface is a single scrolling **control panel** docked on the right (380 px
wide), a thin **menu bar** across the top, and the 3D viewport with overlays. The
heavy sections (Material Test, Performance, Light, Shadow, Screen-Space AO) are
**collapsing headers**, click to expand. The **‹ / ›** strip on the panel's edge
hides/shows the whole panel. Some sections only appear in context: **Scene
Transform** and **Visualization** once a scene is loaded, and the **Light /
Ambient / Env Map / Shadow** sub-panels once you switch into **Lit** mode.

---

## Launching the viewer

```powershell
.\build\Release\apps\viewer\Release\3dgs_viewer.exe data\garden\garden.ply
```

You can also start with no scene at all and load one from the GUI, either
**File → Open Scene…**, or the green **Open Scene…** button at the top of the
right-hand panel. The viewer reads any standard trained 3DGS `.ply`.

<p align="center">
  <img src="docs/gui/09-launch.png" width="100%" alt="The viewer with no scene loaded, showing the green Open Scene button on the right panel"/>
  <br/><em>With no scene loaded, the right panel shows the green <strong>Open Scene…</strong> button
  (top right), click it, or use <strong>File → Open Scene…</strong>, to pick a <code>.ply</code>.</em>
</p>

Useful launch flags (full list in the [README](README.md#command-line-reference)):

```powershell
# GPU index 0, uncapped present mode, custom window size:
3dgs_viewer.exe data\garden\garden.ply -d 0 -i -w 1920 --height 1080
# Hide the GUI entirely (clean viewport):
3dgs_viewer.exe data\garden\garden.ply --no-gui
```

---

## The pipeline at a glance

ReLightGS relights a baked scene by reconstructing geometry and materials from the
Gaussians, then shading it with new lighting. The **Visualization** controls
display each stage in the viewport:

**1 · Depth.** **Depth View** shows the per-pixel distance from the camera to the
surface; the **Near / Far** sliders remap it to a color ramp. **ISO-Opacity Depth**
selects a sharper depth surface.

<p align="center">
  <img src="docs/gui/03-depth.png" width="100%" alt="Reconstructed per-pixel depth"/>
  <br/><em>Reconstructed <strong>depth</strong>, color-coded by distance.</em>
</p>

**2 · Normals.** **Normals** shows the reconstructed surface normals, the
direction each surface faces. **Normal Method** selects how they are computed;
**Sigma Plane** is used for relighting.

<p align="center">
  <img src="docs/gui/04-normals.png" width="100%" alt="Reconstructed surface normals (Sigma Plane)"/>
  <br/><em>Surface <strong>normals</strong>, encoded as color, from the <strong>Sigma Plane</strong> method.</em>
</p>

**3 · Materials.** **Show Labels** recolors the scene by material class. The
labels (from the optional **Auto Label Scene** step) map to PBR parameters:
diffuse, specular, roughness and metallic.

<p align="center">
  <img src="docs/gui/05-labels.png" width="100%" alt="Scene recolored by material class (Show Labels)"/>
  <br/><em><strong>Show Labels</strong>: the scene recolored by material class. This is a debug
  coloring (here, plastics appear blue).</em>
</p>

**4 · Shadows.** With **Shadows** on, the analytic lights cast shadows onto the
scene. **Update Mode** sets how the shadow maps are refreshed: **Real-time**
recomputes them every frame, while **Cached** (the default) recomputes them only
when the light or scene changes, so it stays correct as the light moves while
skipping redundant updates.

<p align="center">
  <img src="docs/gui/02-lit-shadows.png" width="100%" alt="Relit scene with a real-time cast shadow"/>
  <br/><em>An analytic light casting a real-time <strong>shadow</strong> across the scene.</em>
</p>

**5 · Ambient occlusion.** **SSAO+** (in **Screen-Space AO**) darkens creases and
contact points where ambient light is occluded.

<p align="center">
  <img src="docs/gui/07-ssao.png" width="100%" alt="SSAO+ ambient occlusion (debug grayscale)"/>
  <br/><em><strong>Ambient occlusion</strong> (SSAO+, debug grayscale): darkening in the creases,
  between the studs, under the loader arm and inside the treads.</em>
</p>

**6 · The lit result.** The scene is lit by an HDR environment map using IBL.

<p align="center">
  <img src="docs/gui/08-ibl.png" width="100%" alt="Final relit result lit by an HDR environment map"/>
  <br/><em>The final relit image, illuminated by an HDR environment map (IBL), with the environment
  also used as the backdrop.</em>
</p>

---

## Walkthrough

This is the fast path that exercises the core idea of ReLightGS, relighting a
baked scene. Follow it once and the rest of the panel reference will make sense.

1. **Open a scene.** Launch with a `.ply` (or **File → Open Scene…**). You'll
   see the raw, baked Gaussian appearance.
2. **Frame it.** Left-drag to orbit, scroll to zoom. (Full controls below.)
3. **Switch to Lit.** In **Visualization**, click **Lit**. This is the key
   step, it turns on the deferred relighting pipeline and auto-configures sane
   defaults for you: **Sigma Plane** normals, **ISO-Opacity Depth** on, and
   shadows enabled.
4. **Place a light.** Expand **LIGHT**. A point light already exists, drag its
   marker in the viewport, or edit **Position / Color / Intensity**.
5. **Add image-based lighting (optional).** Expand **ENVIRONMENT MAP**, click
   **Open…**, pick an `.hdr`, then turn **IBL [ON]**. Adjust **Intensity** and
   **Rotation**, and toggle **Skybox** to show the HDR in the background.
6. **Turn on shadows.** Expand **SHADOW** → **Shadows [ON]**.
7. **Add contact occlusion.** In **Screen-Space AO**, set the mode to **SSAO+**
   to ground the scene with ambient occlusion.
8. **Save the result.** Click **Capture** to write a PNG of exactly what's in
   the viewport (the GUI is excluded from the capture).

---

## Camera & navigation

There are two camera modes, switched with the **Orbit / FPS** buttons in the
[Camera Controls](#7-camera-controls) section. **Esc** always returns to Orbit.

**Orbit mode (default)**

| Input | Action |
|-------|--------|
| **Left-drag** | Orbit around the target |
| **Right-drag** | Pan the target |
| **Scroll** | Zoom (dolly) in / out |

**Free-fly / FPS mode**

| Input | Action |
|-------|--------|
| **Mouse** | Look around (cursor captured) |
| **W A S D** | Move horizontally |
| **Space / Left-Shift** | Move up / down |
| **Esc** | Exit back to Orbit |

**Keyboard:** `T` / `R` toggle the scene **Transform** / **Rotate** gizmos.

You can also type an exact camera pose into the [Camera](#5-camera) section, or
load one from a JSON file with **Load Camera…**.

---

## Viewport overlays

These are drawn on top of the splats and are independent of the render mode:

- **World grid + axes.** Ground grid with colored world axes, **X = red,
  Y = green, Z = blue**. Toggle and resize in [Scene Transform](#6-scene-transform)
  (**Grid & Axes**, **Grid size**).
- **Orientation cube.** Bottom-left corner; always shows current view
  orientation. (Hidden during a Capture so it isn't baked into the PNG.)
- **Scene gizmo.** A translate/rotate handle on the scene itself, see
  [Scene Transform](#6-scene-transform).
- **Light markers + gizmo.** Each light is drawn as a billboard icon (or a
  wireframe sphere/cone/arrow). The selected light gets a manipulation gizmo,
  drag it to move the light in 3D. Toggle with **Light Gizmo** and switch the
  marker style with **Light Markers (Icon / Wireframe)**. The icon is sized in
  world units, so it looks large when the light sits close to the camera, zoom
  out, switch to **Wireframe**, or turn **Light Gizmo** off for a clean shot.
- **Auto-label path.** During/after auto-labeling, **Capture Debug Viz** draws
  the capture camera path (dashed spline) and per-view frustums.

---

## Panel reference (top → bottom)

Below, each section is documented in the order it appears in the panel. Button
labels match exactly what you see on screen (including the `[ON]` / `[OFF]`
state suffixes).

### 1. Scene

The top block manages the loaded model and the material-labeling workflow.

| Control | What it does |
|---------|--------------|
| **Open Scene…** (green, when empty) / **Open…** | Load a `.ply` scene or a captured `.png`. |
| Scene name + **Close** | Shows the active scene; **Close** unloads it. |
| **Capture Views** (dropdown) | How many viewpoints the auto-labeler renders: 24 / 40 / 80 / 120 / 160 / 240 / 320. The first 40 follow the current orbit sweep; extras are AABB-fitted overviews. More views = better coverage, slower. |
| **Auto Label Scene** | Renders the chosen views, segments each into materials, and lifts per-Gaussian material labels into `…ply.labels.raw.bin`. (See [Material segmentation](README.md#material-segmentation).) |
| **Show Labels** | Recolor the scene by material class instead of appearance, a quick way to inspect segmentation. |
| **Override Fallback Material** | For Gaussians with no label (class 0), apply manual **Dif / Spc / Rgh / Met** values via the four sliders. |
| **Capture Debug Viz** | (Appears after a labeling run.) Draws the capture camera path + frustums, with a per-view table (position, splat count, label count). **sz** slider scales the frustum display. |

See [the pipeline](#the-pipeline-at-a-glance) (step 3) for what **Show Labels**
looks like.

### 2. Capture

A single **Capture** button. It writes a PNG of the current viewport render,
**without** the GUI panel, gizmos, or orientation cube, into the scene's
`captures/` folder. The filename encodes the active mode (e.g.
`bike_initial_depth-iso_003.png`). The status line below reports progress. Use
this to export the exact image you're looking at, in any visualization mode.

The PNG also embeds the scene and camera, so re-opening that captured `.png` (via
**Open Scene…**) reloads the same scene and viewpoint.

### 3. Material Test

A standalone **material lab** (also reachable from the menu bar) for previewing
PBR materials on a sphere array, decoupled from the scene's labels. Expanding the
header (or clicking the menu item) enters the lab; **Exit Material Test** leaves.

**Required:** close the loaded scene first, using the **Close** button in the
Scene section.

| Control | What it does |
|---------|--------------|
| **Mode: All / Rough / Metal / Single** | _All_ = grid of all 46 DMS material classes · _Rough_ = roughness sweep 0→1 on neutral dielectric · _Metal_ = metallic sweep 0→1 on neutral gray · _Single_ = one material with editable properties. |
| **Material** (Single mode) | Pick one of the 46 DMS classes by name (Metal, Glass, Wood, Skin, …). |
| **Roughness / Metallic / Diffuse / Specular F0** | Sliders with a **Class Def** button to snap back to the class default. |
| **LIGHT** | Analytic light toggle + a full Point/Spot/Directional light (position, range, direction, color, intensity) plus an **Ambient** color/strength, all local to the lab. |
| **ENV MAP / IBL** | Independent IBL / Skybox toggles, HDR file, intensity and rotation for the lab, plus the shared **Colour Pipeline / Exposure / Output Tonemap** controls (see [Environment Map / IBL](#11-environment-map--ibl)). |

<p align="center">
  <img src="docs/gui/06-material-lab.png" width="100%" alt="Material Test sphere grid with the scene closed"/>
  <br/><em>Material Test with the scene closed: the DMS material classes shown as a sphere array on
  a checkerboard (note the metals, colored dielectrics and mirror), with the lab controls on the right.</em>
</p>

### 4. Performance

Frame timing and GPU cost.

- **FPS** readout (green).
- Per-pass text metrics and millisecond timings (sort, render, etc.).
- An **ImPlot** rolling graph of GPU pass times, with a **history** slider
  (1–30 s) to set the visible window.

### 5. Camera

Read-out and direct control of the camera pose.

| Control | What it does |
|---------|--------------|
| **Load Camera…** | Load a camera pose from a JSON file. |
| **Position** (X Y Z) | Type an exact world-space camera position. |
| **Rotation (deg)** | Type exact Euler angles. |

Editing either field snaps the camera to that pose (overriding orbit/FPS until
you move again).

### 6. Scene Transform

Position, orient, and scale the whole scene, useful for aligning a model to the
ground plane before lighting it. _(Only shown when a scene is loaded.)_

| Control | What it does |
|---------|--------------|
| **E (translate) / R (rotate)** | Choose what the on-screen gizmo manipulates. |
| **Scene Gizmo [ON/OFF]** | Show/hide the manipulation gizmo in the viewport. |
| **Position / Rotation / Scale (uniform)** | Numeric drag fields for the transform. |
| **Quick Align: −90X / +90X / Flip Y** | One-click rotations to fix common up-axis / orientation mismatches. |
| **Reference View** | Snap the camera to the canonical reference framing. |
| **Reset Transform** | Restore identity (no translation/rotation/scale). |
| **Grid & Axes [ON/OFF]** + **Grid size** | Toggle and resize the ground grid + world axes overlay. |

### 7. Camera Controls

Two buttons, **Orbit** and **FPS**, switch the navigation mode described in
[Camera & navigation](#camera--navigation).

### 8. Visualization

This is the heart of the viewer: it selects what the framebuffer shows and, when
you pick **Lit**, turns on the relighting pipeline. _(Only shown when a scene is
loaded.)_ The depth and normals modes are the G-buffer stages shown in
[The pipeline at a glance](#the-pipeline-at-a-glance).

| Control | What it shows / does |
|---------|----------------------|
| **Depth View [ON/OFF]** | Reconstructed per-pixel depth, remapped between the **Near** / **Far** sliders (tighten Far to the model for a clear gradient). |
| **Normals [ON/OFF]** | Reconstructed surface normals (RGB-encoded). |
| **Lit [ON/OFF]** | The full **deferred relighting** output. Enabling it auto-sets Sigma-Plane normals, ISO-Opacity depth and shadows (the recommended relight config). |
| **Normal Method: Cross / Plane Fit / RaDe Grad / Sigma Plane** | How normals are estimated from depth. _RaDe Grad_ only appears when **RaDe-GS Depth** is on. **Sigma Plane** is the default for Lit and the recommended choice. |
| **RaDe-GS Depth [ON/OFF]** | Use RaDe-GS per-pixel analytic depth instead of weighted-mean depth. |
| **ISO-Opacity Depth [ON/OFF]** + **ISO Threshold** | Take depth at a fixed accumulated-opacity iso-surface (sharper, less "foggy" geometry). |
| **SH Bands** (collapsing) | Toggle spherical-harmonic bands **L0–L3** independently (DC / Linear / Quadratic / Cubic), with **All / None** shortcuts, isolates view-dependent appearance. |
| **Depth Filter: None / Bilateral / Guided** | Edge-aware smoothing of the depth/normal buffer. Bilateral exposes **Sharpness**; Guided exposes **Epsilon**. |

The **Depth / Normals / Lit** modes are mutually exclusive. When **Lit** is on,
the lighting sub-panels below (**LIGHT**, **AMBIENT**, **ENVIRONMENT MAP**,
**SHADOW**) and the **Screen-Space AO** panel become available.

### 9. Light

Analytic lights for the relit scene. _(Inside the Lit sub-panel; expand **LIGHT**.)_

| Control | What it does |
|---------|--------------|
| **Direct Light [ON/OFF]** | Master switch for all analytic lights. |
| **Lights (n/8)** list | Up to 8 lights. Each row has an enable checkbox and a select row; `[S]` marks a shadow-caster. **+ Add** clones the selected light; **Remove** deletes it. |
| **Type: Point / Spot / Directional** | Light type for the selected light. |
| **Light Gizmo [ON/OFF]** | Show/hide the in-viewport light markers and drag gizmo. |
| **Light Markers: Icon / Wireframe** | Billboard icon vs. wireframe sphere/cone/arrow. |
| **Cast Shadow [ON/OFF]** | Per-light shadow toggle (the selected light). |
| **Position / Range / Direction / Inner & Outer Angle** | Type-dependent placement (Point = position+range, Spot = +direction+cone angles, Directional = direction only). |
| **Color / Intensity** | Light color and brightness (0–20). |

Tip: click a selected row again to **deselect** it, that hides its gizmo
without disabling the light.

### 10. Ambient

A constant ambient term and global specular weight. _(Collapsing header inside
the Lit sub-panel.)_ Controls: **Color**, **Strength** (0–2), and **Specular**
(0–2).

### 11. Environment Map / IBL

Image-based lighting from an HDR environment map, the main relighting source.
_(Collapsing header inside the Lit sub-panel.)_

| Control | What it does |
|---------|--------------|
| **IBL [ON/OFF]** | Use the HDR as diffuse + specular image-based lighting. |
| **Skybox [ON/OFF]** | Also draw the HDR as the background. |
| **HDR File** + **Open…** | Load a `.hdr` environment map. |
| **Intensity** | Scale the environment's contribution. |
| **Colour Pipeline** | **Linear HDR** (default): each Gaussian's colour is decoded to linear before blending, the environment stays linear HDR, shading and compositing happen in linear space, and exposure, tonemap and sRGB encoding are applied once at the end. **LDR (legacy)**: the environment is tonemapped per texel before IBL and the Gaussian colour is used as is; presets saved before this option existed load in this mode. Switching rebuilds the IBL maps (cached per mode next to the `.hdr`). |
| **Exposure** | _(Linear HDR only.)_ Global scale on the final linear image. |
| **Output Tonemap** | _(Linear HDR only.)_ **Clip** (the TensoIR/GS-IR evaluation protocol) or **ACES filmic** for viewing bright environments. |
| **Material switches** | _(Linear HDR only.)_ **Label diffuse weight** (off by default) also scales the colour by each label's diffuse value, as the previous method did. **Measured F0 per label** (off) uses measured dielectric reflectance. **Diffuse transmission (foliage)** (off) lets light from behind thin leaves shine through; it suits single leaves, not dense foliage or lawns. |
| **Rotation (X Y Z)** | Rotate the lighting environment around the scene (degrees). |

See the IBL result in [the pipeline](#the-pipeline-at-a-glance) (step 6), the model
lit by an HDR with the environment as the backdrop.

### 12. Shadow

Shadowing for the analytic lights. _(Collapsing header inside the Lit sub-panel.)_

| Control | What it does |
|---------|--------------|
| **Shadows [ON/OFF]** | Master shadow toggle. |
| **Update Mode: Real-time / Cached** | **Real-time** recomputes the shadow maps every frame; **Cached** (the default) recomputes them only when the light or scene changes, so it stays correct as the light moves while skipping redundant updates. |
| **Bias** | Depth bias to suppress shadow acne (logarithmic). |
| **Depth Mode: Weighted / RaDe-GS / Iso-Opacity** | Which depth the shadow map uses. _Iso-Opacity_ (with **ISO Threshold**, default 0.2) is the default for Lit. |
| **Shadow Debug: None / Factor / Depths / Face** | Visualize the shadow term: _Factor_ = grayscale (white = lit), _Depths_ = depth-compare channels, _Face_ = point-light cubemap face. |

### 13. Screen-Space AO

Real-time ambient occlusion to ground the scene in contact shadows. _(Collapsing
header; available in Lit mode.)_

The method ReLightGS uses is **SSAO**, specifically **SSAO+**, a view-space
hemisphere SSAO with an edge-preserving bilateral blur. Set **Mode = SSAO+** and
tune:

| Control | What it does |
|---------|--------------|
| **Radius** | World-space hemisphere radius (scale to the scene). |
| **Bias** | Depth bias to prevent self-occlusion acne on flat surfaces. |
| **Power Exponent** | Visibility curve `pow(1 − occ, exp)`, higher = darker. |
| **Samples** | Per-frame hemisphere samples (32–64 is a good balance). |
| **Strength** | Final AO multiplier. |
| **Blur Sharpness / Blur Radius** | Edge-preserving bilateral blur. |
| **Debug: SSAO+ Grayscale** | View the raw AO (white = unoccluded, black = fully occluded). |

See [the pipeline](#the-pipeline-at-a-glance) (step 5) for the SSAO+ result.

> The **Mode** dropdown also lists **GTAO / HBAO / HBAO+ / MXAO** and a per-Gaussian
> **Baked Gaussian SSAO** path. These are **experimental** alternatives kept for
> comparison. SSAO+ is the supported default; the others are there to try.

### 14. Menu bar

Top of the window, always available (even when the panel is collapsed):

- **File → Open Scene…** (Ctrl+O), load a `.ply` / `.png`.
- **Material Test**, toggle the [Material Test](#3-material-test) lab globally.

---

## Tips

- **Lit unlocks the lighting controls.** Most relighting options (lights, IBL,
  shadows, screen-space AO) stay hidden until you switch on **Visualization → Lit**.
- **Tighten Far for a readable depth view.** In Depth View, lower **Far** to about
  the model's size; otherwise the depth flattens into a single-color silhouette
  instead of a near-to-far gradient.
- **Prefer Sigma Plane normals.** It's the default in Lit mode and gives the
  cleanest reconstructed normals.
- **Keep ISO-Opacity Depth on.** It's another Lit default; it reconstructs sharper
  geometry than weighted-mean depth, which is what the relight builds on.
- **Hide the panel to judge the image.** The **‹ / ›** strip collapses the whole
  panel for an unobstructed view; the menu bar stays put, so File and Material
  Test are still reachable.
- **Captures leave out the GUI.** The **Capture** button saves only the viewport,
  so the panel, gizmos, grid and orientation cube are hidden automatically and
  never end up in your PNG.
- **Keep the light marker out of the way.** The icon is sized in world units, so
  it looks oversized up close; switch **Light Markers** to **Wireframe**, or turn
  **Light Gizmo** off, for a clean shot.
- **Esc returns you to Orbit.** It always exits FPS / free-fly mode back to orbit
  navigation.

---

*See [Installation](README.md#installation) in the README to set up and build the
viewer.*

# Full evaluation over all 4 TensoIR Synthetic scenes — GS-IR protocol
# Run from the ReLightGS-Vulkan root directory
#
# Replicates GS-IR (CVPR 2024) evaluation:
#   - 5 envmaps: bridge, city, fireplace, forest, night
#   - Metrics: PSNR / SSIM / LPIPS (VGG)  +  Normal MAE
#   - Full-image comparison (no alpha masking) via --gsir-protocol
#
# Prerequisites:
#   build\Release\apps\viewer\Release\3dgs_viewer.exe
#   data\<scene>\<scene>.ply          for each scene
#   datasets\TensoIR\<scene>\         for each scene
#   datasets\TensoIR\high_res_envmaps_1k\<env>.hdr

$EXE     = "build\Release\apps\viewer\Release\3dgs_viewer.exe"
$ENVDIR  = "datasets\TensoIR\high_res_envmaps_1k"
$ENVMAPS = @("bridge", "city", "fireplace", "forest", "night")
$WIDTH   = 800
$HEIGHT  = 800
# Use the repo's .venv if present, otherwise python on PATH.
$PYTHON  = if (Test-Path ".\.venv\Scripts\python.exe") { ".\.venv\Scripts\python.exe" } else { "python" }

$SCENES = @(
    @{ name = "lego";      preset = "evaluation\lego_eval_preset.json" },
    @{ name = "armadillo"; preset = "evaluation\lego_eval_preset.json" },
    @{ name = "ficus";     preset = "evaluation\lego_eval_preset.json" },
    @{ name = "hotdog";    preset = "evaluation\lego_eval_preset.json" }
)

if (-not (Test-Path $EXE)) { Write-Error "Executable not found: $EXE"; exit 1 }

foreach ($scene in $SCENES) {
    $name   = $scene.name
    $PLY    = "data\$name\$name.ply"
    $JSON   = "datasets\TensoIR\$name\transforms_test.json"
    $GT     = "datasets\TensoIR\$name"
    $PRESET = $scene.preset

    if (-not (Test-Path $PLY)) {
        Write-Warning "PLY not found for $name ($PLY), skipping"
        continue
    }
    if (-not (Test-Path $JSON)) {
        Write-Warning "transforms_test.json not found for $name, skipping"
        continue
    }

    Write-Host "`n========================================" -ForegroundColor Yellow
    Write-Host "  Scene: $name" -ForegroundColor Yellow
    Write-Host "========================================" -ForegroundColor Yellow

    # Normal pass
    Write-Host "--- Rendering normals ---" -ForegroundColor Cyan
    & ".\$EXE" $PLY `
        --eval-json    $JSON `
        --eval-mode    normal `
        --eval-preset  $PRESET `
        --eval-width   $WIDTH `
        --eval-height  $HEIGHT

    # Relight pass for each envmap
    foreach ($env in $ENVMAPS) {
        $HDR = "$ENVDIR\$env.hdr"
        if (-not (Test-Path $HDR)) { Write-Warning "HDR not found: $HDR, skipping"; continue }

        Write-Host "--- Relighting: $env ---" -ForegroundColor Cyan
        & ".\$EXE" $PLY `
            --eval-json    $JSON `
            --eval-envmap  $HDR `
            --eval-mode    relight `
            --eval-preset  $PRESET `
            --eval-width   $WIDTH `
            --eval-height  $HEIGHT
    }

    # Evaluate normal
    & $PYTHON evaluation\evaluate.py `
        --renders  "evaluation\$name\normal" `
        --gt-dir   $GT `
        --mode     normal `
        --scene    $name `

    # Evaluate each envmap
    foreach ($env in $ENVMAPS) {
        & $PYTHON evaluation\evaluate.py `
            --renders  "evaluation\$name\relight\$env" `
            --gt-dir   $GT `
            --mode     relight `
            --envmap   $env `
            --scene    $name `
        }
}

Write-Host "`n========================================" -ForegroundColor Green
Write-Host "  All scenes done - Summary" -ForegroundColor Green
Write-Host "========================================" -ForegroundColor Green
& $PYTHON evaluation\aggregate.py

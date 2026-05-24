# Full 5-envmap batch evaluation for lego scene
# Run from the ReLightGS-Vulkan root directory
# Pre-requisite: TensoIR lego dataset at datasets/TensoIR/lego/ (for GT images)
#
# Usage:
#   .\run_eval.ps1                                                            # default preset
#   .\run_eval.ps1 -Preset evaluation\lego_eval_preset_uniform.json          # uniform material
#   .\run_eval.ps1 -Preset evaluation\lego_eval_preset_labels.json           # label materials

param(
    [string] $Preset = "evaluation\lego_eval_preset.json"
)

$EXE     = "build\Release\apps\viewer\Release\3dgs_viewer.exe"
$PLY     = "data\lego\lego.ply"
$JSON    = "datasets\TensoIR\lego\transforms_test.json"
$ENVDIR  = "datasets\TensoIR\high_res_envmaps_2k"
$ENVMAPS = @("bridge", "city", "fireplace", "forest", "night")
$WIDTH   = 800
$HEIGHT  = 800
$PRESET  = $Preset

# Verify prerequisites
if (-not (Test-Path $EXE))  { Write-Error "Executable not found: $EXE"; exit 1 }
if (-not (Test-Path $PLY))  { Write-Error "PLY not found: $PLY"; exit 1 }
if (-not (Test-Path $JSON)) {
    Write-Error "transforms_test.json not found: $JSON"
    Write-Host "Download lego.zip from https://zenodo.org/records/7880113 and extract to datasets/TensoIR/lego/"
    exit 1
}

# Run normal pass once (environment-independent)
Write-Host "=== Rendering normals ===" -ForegroundColor Cyan
& ".\$EXE" $PLY `
    --eval-json    $JSON `
    --eval-mode    normal `
    --eval-preset  $PRESET `
    --eval-width   $WIDTH `
    --eval-height  $HEIGHT

# Run relight pass for each envmap
foreach ($env in $ENVMAPS) {
    $HDR = "$ENVDIR\$env.hdr"
    if (-not (Test-Path $HDR)) { Write-Warning "HDR not found: $HDR, skipping"; continue }

    Write-Host "=== Relighting: $env ===" -ForegroundColor Cyan
    & ".\$EXE" $PLY `
        --eval-json    $JSON `
        --eval-envmap  $HDR `
        --eval-mode    relight `
        --eval-preset  $PRESET `
        --eval-width   $WIDTH `
        --eval-height  $HEIGHT
}

Write-Host "=== Renders done. Running evaluate.py ===" -ForegroundColor Green

$GT = "datasets\TensoIR\lego"
python evaluation\evaluate.py --renders evaluation\lego\normal --gt-dir $GT --mode normal --scene lego

foreach ($env in $ENVMAPS) {
    python evaluation\evaluate.py `
        --renders  "evaluation\lego\relight\$env" `
        --gt-dir   $GT `
        --mode     relight `
        --envmap   $env `
        --scene    lego
}

Write-Host "=== Summary ===" -ForegroundColor Green
python evaluation\aggregate.py

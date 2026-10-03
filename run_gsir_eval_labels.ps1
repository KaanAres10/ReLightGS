# run_gsir_eval_labels.ps1
# Renders (headless) with per-label material assignments (show_undefined_material=false),
# then evaluates with GS-IR's own relight_eval.py and normal_eval.py.
#
# -Preset  render-settings preset (default: the canonical labels preset)
# -OutRoot output root for renders and metrics (default: evaluation, the canonical location);
#          use a separate root for variants, e.g. -OutRoot evaluation_hdr_labels
# -Prune   after scoring each scene, delete the unscored render copies (relight_sky,
#          relight_white_bg, normal_nobg, staging); keeps relight/, normal/ and metrics.
#          A full run otherwise needs ~28 GB of disk per configuration.

param(
    [string]$Preset  = "evaluation\lego_eval_preset_labels.json",
    [string]$OutRoot = "evaluation",
    [switch]$Prune
)

$PYTHON  = "C:\Users\aresk\AppData\Local\Programs\Python\Python313\python.exe"
$EXE     = "build\Release\apps\viewer\Release\3dgs_viewer.exe"
$GSIRDIR = "external\GS-IR"
$ENVDIR  = "datasets\TensoIR\high_res_envmaps_2k"
$ENVMAPS = @("bridge", "city", "fireplace", "forest", "night")
$SCENES  = @("lego", "armadillo", "ficus", "hotdog")
$WIDTH   = 800
$HEIGHT  = 800
$PRESET  = $Preset

if (-not (Test-Path $EXE))    { Write-Error "Executable not found: $EXE"; exit 1 }
if (-not (Test-Path $PRESET)) { Write-Error "Preset not found: $PRESET"; exit 1 }
New-Item -ItemType Directory -Force $OutRoot | Out-Null
$OUTABS = (Resolve-Path $OutRoot).Path
Write-Host "Preset: $PRESET   Output root: $OUTABS" -ForegroundColor Yellow

foreach ($scene in $SCENES) {
    $PLY  = "data\$scene\$scene.ply"
    $JSON = "datasets\TensoIR\$scene\transforms_test.json"
    $GT   = (Resolve-Path "datasets\TensoIR\$scene").Path

    if (-not (Test-Path $PLY))  { Write-Warning "PLY not found: $PLY, skipping $scene"; continue }
    if (-not (Test-Path $JSON)) { Write-Warning "transforms_test.json not found: $JSON, skipping $scene"; continue }

    Write-Host "`n========================================" -ForegroundColor Yellow
    Write-Host "  Scene: $scene  [label materials]" -ForegroundColor Yellow
    Write-Host "========================================" -ForegroundColor Yellow

    # --- Render normals (headless — no window shown) ---
    Write-Host "  Rendering normals..." -ForegroundColor Cyan
    & ".\$EXE" $PLY `
        --eval-json    $JSON `
        --eval-mode    normal `
        --eval-preset  $PRESET `
        --eval-out     $OutRoot `
        --eval-width   $WIDTH `
        --eval-height  $HEIGHT

    # --- Render relight for each envmap (headless) ---
    foreach ($env in $ENVMAPS) {
        $HDR = "$ENVDIR\$env.hdr"
        if (-not (Test-Path $HDR)) { Write-Warning "HDR not found: $HDR, skipping"; continue }

        Write-Host "  Rendering relight: $env..." -ForegroundColor Cyan
        & ".\$EXE" $PLY `
            --eval-json    $JSON `
            --eval-envmap  $HDR `
            --eval-mode    relight `
            --eval-preset  $PRESET `
            --eval-out     $OutRoot `
            --eval-width   $WIDTH `
            --eval-height  $HEIGHT
    }

    # --- Stage relight files ---
    $relightStage = "$OutRoot\$scene\gsir_relight"
    New-Item -ItemType Directory -Force $relightStage | Out-Null
    foreach ($env in $ENVMAPS) {
        $srcDir = "$OutRoot\$scene\relight\$env"
        if (-not (Test-Path $srcDir)) { Write-Warning "Missing: $srcDir"; continue }
        Get-ChildItem "$srcDir\*.png" | ForEach-Object {
            if ($_.BaseName -match "(\d+)$") {
                $idx = [int]$Matches[1]
                Copy-Item $_.FullName ("$relightStage\{0:D5}_{1}.png" -f $idx, $env) -Force
            }
        }
    }
    Write-Host "  Staged relight -> $relightStage" -ForegroundColor Cyan

    # --- Stage normal files (background → [128,128,255] sentinel) ---
    $normalStage = "$OutRoot\$scene\gsir_output"
    $normalSrc   = "$OutRoot\$scene\normal"
    if (Test-Path $normalSrc) {
        & $PYTHON evaluation\prep_normals_for_gsir.py $normalSrc $GT "$normalStage\normal"
    } else {
        Write-Warning "No normal renders for $scene"
    }

    $relightAbs = (Resolve-Path $relightStage).Path
    $normalAbs  = (Resolve-Path $normalStage).Path

    Push-Location $GSIRDIR

    # --- Relight eval ---
    Write-Host "  Running relight_eval.py..." -ForegroundColor Green
    $relightOut = & $PYTHON relight_eval.py --output_dir $relightAbs --gt_dir $GT
    $relightOut | ForEach-Object { Write-Host "    $_" }

    foreach ($env in $ENVMAPS) {
        $psnrLine  = $relightOut | Where-Object { $_ -match "^$env psnr_avg:"  }
        $ssimLine  = $relightOut | Where-Object { $_ -match "^$env ssim_avg:"  }
        $lpipsLine = $relightOut | Where-Object { $_ -match "^$env lpips_avg:" }
        if (-not ($psnrLine -and $ssimLine -and $lpipsLine)) { continue }

        $psnr  = [double]($psnrLine  -replace ".*psnr_avg:\s*",  "")
        $ssim  = [double]($ssimLine  -replace ".*ssim_avg:\s*",  "")
        $lpips = [double]($lpipsLine -replace ".*lpips_avg:\s*", "")

        [ordered]@{ n_frames = 200; skipped = 0; PSNR = $psnr; SSIM = $ssim; LPIPS = $lpips } `
            | ConvertTo-Json `
            | Set-Content "$OUTABS\$scene\metrics_relight_$env.json"
    }

    # --- Normal eval ---
    Write-Host "  Running normal_eval.py..." -ForegroundColor Green
    $normalOut = & $PYTHON normal_eval.py --output_dir $normalAbs --gt_dir $GT
    $normalOut | ForEach-Object { Write-Host "    $_" }

    $maeLine = $normalOut | Where-Object { $_ -match "^MAE:" }
    if ($maeLine -match "gs=([\d.]+)") {
        $mae = [double]$Matches[1]
        [ordered]@{ n_frames = 200; skipped = 0; Normal_MAE_deg = $mae } `
            | ConvertTo-Json `
            | Set-Content "$OUTABS\$scene\metrics_normal.json"
    }

    Pop-Location

    if ($Prune) {
        foreach ($d in @("relight_sky", "relight_white_bg", "normal_nobg", "gsir_relight", "gsir_output")) {
            if (Test-Path "$OutRoot\$scene\$d") { Remove-Item "$OutRoot\$scene\$d" -Recurse -Force }
        }
        Write-Host "  Pruned unscored render copies for $scene" -ForegroundColor DarkGray
    }
}

Write-Host "`n========================================" -ForegroundColor Green
Write-Host "  All scenes done [label materials] - Summary" -ForegroundColor Green
Write-Host "========================================" -ForegroundColor Green
& $PYTHON evaluation\aggregate.py --root $OutRoot

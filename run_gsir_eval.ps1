# run_gsir_eval.ps1
# Runs GS-IR's own relight_eval.py and normal_eval.py directly,
# saves results as JSON files (same format as evaluate.py) so aggregate.py works.

$PYTHON  = "C:\Users\aresk\AppData\Local\Programs\Python\Python313\python.exe"
$GSIRDIR = "external\GS-IR"
$ENVMAPS = @("bridge", "city", "fireplace", "forest", "night")
$SCENES  = @("lego", "armadillo", "ficus", "hotdog")

foreach ($scene in $SCENES) {
    $GT = (Resolve-Path "datasets\TensoIR\$scene").Path

    Write-Host "`n========================================" -ForegroundColor Yellow
    Write-Host "  Scene: $scene" -ForegroundColor Yellow
    Write-Host "========================================" -ForegroundColor Yellow

    # --- Stage relight files ---
    $relightStage = "evaluation\$scene\gsir_relight"
    New-Item -ItemType Directory -Force $relightStage | Out-Null
    foreach ($env in $ENVMAPS) {
        $srcDir = "evaluation\$scene\relight\$env"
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
    $normalStage = "evaluation\$scene\gsir_output"
    $normalSrc   = "evaluation\$scene\normal"
    if (Test-Path $normalSrc) {
        & $PYTHON evaluation\prep_normals_for_gsir.py $normalSrc $GT "$normalStage\normal"
    } else {
        Write-Warning "No normal renders for $scene"
    }

    $relightAbs = (Resolve-Path $relightStage).Path
    $normalAbs  = (Resolve-Path $normalStage).Path

    Push-Location $GSIRDIR

    # --- Relight eval: capture stdout, display, parse, write JSON ---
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
            | Set-Content "..\..\evaluation\$scene\metrics_relight_$env.json"
    }

    # --- Normal eval: capture stdout, display, parse, write JSON ---
    Write-Host "  Running normal_eval.py..." -ForegroundColor Green
    $normalOut = & $PYTHON normal_eval.py --output_dir $normalAbs --gt_dir $GT
    $normalOut | ForEach-Object { Write-Host "    $_" }

    $maeLine = $normalOut | Where-Object { $_ -match "^MAE:" }
    if ($maeLine -match "gs=([\d.]+)") {
        $mae = [double]$Matches[1]
        [ordered]@{ n_frames = 200; skipped = 0; Normal_MAE_deg = $mae } `
            | ConvertTo-Json `
            | Set-Content "..\..\evaluation\$scene\metrics_normal.json"
    }

    Pop-Location
}

Write-Host "`n========================================" -ForegroundColor Green
Write-Host "  All scenes done - Summary" -ForegroundColor Green
Write-Host "========================================" -ForegroundColor Green
& $PYTHON evaluation\aggregate.py

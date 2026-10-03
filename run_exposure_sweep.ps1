# run_exposure_sweep.ps1
# Chooses a single global brightness factor on the held-out TensoIR val split
# (transforms_val.json, 10 views per scene with relit GT for all 5 envmaps), never on test.
# The method itself uses exposure 1.0 (no calibration); this sweep produced the
# calibration ablation (exposure 1.5, *_hdr_valexp.json presets).
#
#   -Mode hdr : sweeps "exposure" of the linear-HDR preset (default values 0.5 .. 4)
#   -Mode ldr : parity check, sweeps "env_map_intensity" of the legacy LDR preset (3 .. 7)
#   -Override : extra preset keys for val-only A/Bs, e.g. -Override @{hdr_decode_stage=2}
#
# Selection rule (fixed before running): max mean val PSNR over 4 scenes x 5 envmaps;
# SSIM/LPIPS are reported only. Result: <OutRoot>\sweep_summary.json.

param(
    [ValidateSet("hdr", "ldr")] [string]$Mode = "hdr",
    [double[]]$Values,
    [string]$BasePreset,
    [string]$OutRoot,
    [hashtable]$Override = @{}
)

$PYTHON  = "C:\Users\aresk\AppData\Local\Programs\Python\Python313\python.exe"
$EXE     = "build\Release\apps\viewer\Release\3dgs_viewer.exe"
$ENVDIR  = "datasets\TensoIR\high_res_envmaps_2k"
$ENVMAPS = @("bridge", "city", "fireplace", "forest", "night")
$SCENES  = @("lego", "armadillo", "ficus", "hotdog")

if ($Mode -eq "hdr") {
    $PARAM = "exposure"
    if (-not $Values)     { $Values = @(0.5, 1.0, 1.5, 2.0, 3.0, 4.0) }
    if (-not $BasePreset) { $BasePreset = "evaluation\lego_eval_preset_labels_hdr.json" }
} else {
    $PARAM = "env_map_intensity"
    if (-not $Values)     { $Values = @(3.0, 4.0, 5.0, 6.0, 7.0) }
    if (-not $BasePreset) { $BasePreset = "evaluation\lego_eval_preset_labels.json" }
}
if (-not $OutRoot) { $OutRoot = "evaluation_sweep\$Mode" }

if (-not (Test-Path $EXE))        { Write-Error "Executable not found: $EXE"; exit 1 }
if (-not (Test-Path $BasePreset)) { Write-Error "Preset not found: $BasePreset"; exit 1 }
New-Item -ItemType Directory -Force "$OutRoot\presets" | Out-Null

foreach ($v in $Values) {
    $tag = "v_{0}" -f $v.ToString("0.###", [Globalization.CultureInfo]::InvariantCulture)
    $preset = Get-Content $BasePreset -Raw | ConvertFrom-Json
    $preset | Add-Member -NotePropertyName $PARAM -NotePropertyValue $v -Force
    foreach ($k in $Override.Keys) { $preset | Add-Member -NotePropertyName $k -NotePropertyValue $Override[$k] -Force }
    $presetPath = "$OutRoot\presets\$tag.json"
    $preset | ConvertTo-Json | Set-Content $presetPath

    Write-Host "`n=== $PARAM = $v  ($tag) ===" -ForegroundColor Yellow
    foreach ($scene in $SCENES) {
        foreach ($env in $ENVMAPS) {
            if (Test-Path "$OutRoot\$tag\$scene\relight\$env\r_9.png") { continue }  # resume
            Write-Host "  $scene / $env" -ForegroundColor Cyan
            & ".\$EXE" "data\$scene\$scene.ply" `
                --eval-json    "datasets\TensoIR\$scene\transforms_val.json" `
                --eval-envmap  "$ENVDIR\$env.hdr" `
                --eval-mode    relight `
                --eval-preset  $presetPath `
                --eval-out     "$OutRoot\$tag" `
                --eval-width   800 `
                --eval-height  800 2>&1 | Out-Null
        }
    }
}

& $PYTHON evaluation\sweep_summary.py --root $OutRoot --param $PARAM

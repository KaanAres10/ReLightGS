param(
    [string]$Scene     = "C:\Users\aresk\Desktop\ReLightGS-Vulkan\data\garden\garden.ply",
    [string]$Exe       = "C:\Users\aresk\Desktop\ReLightGS-Vulkan\build\Release\apps\viewer\Release\3dgs_viewer.exe",
    [string]$OutDir    = "C:\Users\aresk\Desktop\ReLightGS-Vulkan\video_output",
    [string]$Preset    = "",
    [int]   $Frames    = 120,   # frames per stage (120 = 4 s/stage @ 30 fps)
    [float] $XfadeDur  = 0.6,   # cross-fade between clips (s)
    [float] $IntroDur  = 3.0,   # title card duration (s)
    [float] $HoldDur   = 1.8,   # how long to rest on the final lit shot (s)
    [string]$Font      = 'bahnschrift',  # caption font: bahnschrift | segoe | centurygothic | arial
    [switch]$NoBox,             # remove ONLY the backdrop gradient; captions otherwise unchanged
    [switch]$NoCapture          # re-encode the existing frames only (skip capture) — e.g. caption tweaks
)

# ── Stage metadata (ORDER MUST MATCH the C++ `stages` vector in runVideoCapture) ─
# step, label, technique (white), plain-language note (gray), header colour.
# NB: no commas in any text -- a comma is the filtergraph filter separator.
$stages = @(
    [PSCustomObject]@{ step=1; label='INPUT';               desc='Trained 3D Gaussian Splatting Scene';      note='Vanilla Gaussian .ply as our starting point';            color='0x00CCFF' },  # cyan
    [PSCustomObject]@{ step=2; label='DEPTH ESTIMATION';    desc='Iso-Opacity Surface Depth';                note='Depth of the first splat where opacity crosses a threshold'; color='0x4CD964' },  # green
    [PSCustomObject]@{ step=2; label='NORMAL ESTIMATION';   desc='Max-Density Plane Normals';                note='Normal from the max-density plane of each Gaussian';      color='0xFF66B3' },  # pink
    [PSCustomObject]@{ step=2; label='MATERIAL ESTIMATION'; desc='Dense Material Segmentation (DMS)';        note='AI model segments images and assigns labels to Gaussians'; color='0xFFB347' }, # orange
    [PSCustomObject]@{ step=3; label='VISIBILITY';          desc='Shadow Maps';                              note='Compares each point against a depth map from the light';  color='0x9D8CFF' },  # purple
    [PSCustomObject]@{ step=3; label='VISIBILITY';          desc='Screen-Space Ambient Occlusion (SSAO)';    note='Samples nearby depth in a hemisphere to find occlusion';  color='0x9D8CFF' },  # purple
    [PSCustomObject]@{ step=4; label='RELIGHTING';          desc='Deferred relighting from the computed G-buffer'; note='Cook-Torrance GGX BRDF shades the combined G-buffer'; color='0xFFCC00' }   # gold
)
$N = $stages.Count

# Per-stage frame count: 'half' stages (shadow + SSAO) share one visibility slot.
function StageFrames($s) { if ($s.half) { [int][math]::Floor($Frames / 2) } else { $Frames } }

# ── Validation ────────────────────────────────────────────────────────────────
if (-not (Test-Path $Exe))   { Write-Error "Exe not found: $Exe";    exit 1 }
if (-not (Test-Path $Scene)) { Write-Error "Scene not found: $Scene"; exit 1 }

$ffmpegOk = [bool](Get-Command ffmpeg -ErrorAction SilentlyContinue)
if (-not $ffmpegOk) { Write-Warning "ffmpeg not in PATH -- frames captured but no video assembled." }

# Inputs = intro + N stages  =>  N+1 inputs  =>  N cross-fades.
$bodyFrames = 0; foreach ($s in $stages) { $bodyFrames += (StageFrames $s) }
$totalSec = [math]::Round($IntroDur + ($bodyFrames / 30.0) + $HoldDur - $N * $XfadeDur, 1)

Write-Host ""
Write-Host "=== ReLightGS Pipeline Video ==="
Write-Host "  Scene   : $Scene"
Write-Host "  Output  : $OutDir"
Write-Host "  Frames  : $Frames / stage   (~$totalSec s final, intro + $N stages + hold)"
if ($Preset) { Write-Host "  Preset  : $Preset" }
Write-Host ""

# ── 1. Capture frames (single smooth behind-far arc, baked by the C++ path) ─────
$framesDir = Join-Path $OutDir 'frames'
if ($NoCapture) {
    Write-Host "  -NoCapture: re-encoding existing frames (skipping capture)."
} else {
    # Clean slate: wipe any leftover frames first. A previous run with a different
    # --video-frames count leaves stale frames the capture won't overwrite, which
    # would pollute the assembled video (wrong content under each caption).
    if (Test-Path $framesDir) { Remove-Item (Join-Path $framesDir '*.png') -Force -ErrorAction SilentlyContinue }

    $captureArgs = @($Scene, '--video-capture', $OutDir, '--video-frames', $Frames)
    if ($Preset) {
        if (-not (Test-Path $Preset)) { Write-Warning "Preset not found: $Preset -- ignoring" }
        else { $captureArgs += '--video-preset', $Preset }
    }
    & $Exe @captureArgs
    if ($LASTEXITCODE -ne 0) { Write-Error "Capture failed (exit $LASTEXITCODE) -- not encoding stale frames."; exit 1 }
}

if (-not (Test-Path $framesDir)) { Write-Error "Frame dir missing -- capture failed."; exit 1 }
if (-not $ffmpegOk)              { Write-Host "Frames: $framesDir"; exit 0 }

# ── 2. Fonts ──────────────────────────────────────────────────────────────────
# drawtext's fontfile cannot take a Windows path containing a ':' (parsed as an
# AVOption separator at TWO levels). Bullet-proof fix: copy the TTFs into the
# output dir and reference them by a relative colon-free name, with the ffmpeg
# working directory set to $OutDir.  (Also: inside drawtext the frame height is
# 'h'/'H' -- 'ih' is only valid in drawbox.)
# Caption font selectable via -Font (default Bahnschrift). Copy the chosen reg/bold TTFs
# in as colon-free relative names. Bahnschrift is one variable TTF (no separate bold file),
# so its header stays distinct via colour + all-caps rather than weight.
$fontMap = @{
    bahnschrift   = @('bahnschrift.ttf','bahnschrift.ttf')
    segoe         = @('segoeui.ttf','seguisb.ttf')
    centurygothic = @('gothic.ttf','gothicb.ttf')
    arial         = @('arial.ttf','ariblk.ttf')
}
$sel = $fontMap[$Font.ToLower()]
if (-not $sel) { Write-Warning "Unknown -Font '$Font'; using bahnschrift"; $sel = $fontMap['bahnschrift'] }
Copy-Item "C:\Windows\Fonts\$($sel[0])" (Join-Path $OutDir 'font_reg.ttf')  -Force
Copy-Item "C:\Windows\Fonts\$($sel[1])" (Join-Path $OutDir 'font_bold.ttf') -Force

Push-Location $OutDir   # so 'font_*.ttf' and 'frames/...' resolve without a drive colon

# Smooth lower-third gradient (transparent at top -> dark at bottom), overlaid behind the
# captions. CONTINUOUS power curve (no clamp/plateau, so no uniform 'box'); short (~165px)
# so it just rises above the header, and LOW density (max ~0.59) so it stays subtle.
# Skipped entirely in -NoBox mode (no backdrop at all).
if (-not $NoBox) {
    & ffmpeg -y -loglevel error -f lavfi -i "color=c=black:s=1600x165" -vf "format=rgba,geq=r=0:g=0:b=0:a=150*pow(Y/H\,0.5)" -frames:v 1 lt_grad.png
}

# ── 3. Intro title card ───────────────────────────────────────────────────────
# Edit the two text lines below to match your paper's title.
$introOut = Join-Path $OutDir 'intro.mp4'
$introVf  = @(
    "drawbox=x=0:y=0:w=iw:h=ih:color=black@0.58:t=fill",
    "drawtext=fontfile=font_bold.ttf:fontsize=78:fontcolor=white:shadowx=2:shadowy=2:x=(w-tw)/2:y=h*0.38:text=ReLightGS",
    "drawtext=fontfile=font_reg.ttf:fontsize=42:fontcolor=0xFFCC00:shadowx=2:shadowy=2:x=(w-tw)/2:y=h*0.38+104:text=Relighting Existing 3D Gaussian Splatting Scenes",
    "drawtext=fontfile=font_reg.ttf:fontsize=42:fontcolor=0xFFCC00:shadowx=2:shadowy=2:x=(w-tw)/2:y=h*0.38+160:text=Without Retraining",
    "fade=t=in:st=0:d=0.5"
) -join ','

Write-Host "  Intro card..."
& ffmpeg @(
    '-y', '-loglevel', 'warning',
    '-loop', '1', '-framerate', '30', '-t', "$IntroDur",
    '-i', 'frames/0000.png',
    '-vf', $introVf,
    '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18',
    $introOut
)

# ── 4. Encode each stage with a 3-line caption overlay ────────────────────────
$stageFiles = @()
$holdFrames = [int][math]::Round($HoldDur * 30)
$startNum   = 0   # cumulative — stages can have different lengths now

for ($i = 0; $i -lt $N; $i++) {
    $s         = $stages[$i]
    $sf        = StageFrames $s
    $stageFile = Join-Path $OutDir "stage_$i.mp4"
    $stageFiles += $stageFile
    $isLast    = ($i -eq $N - 1)

    $header = "$($s.label)"

    # 'text=' is LAST in every drawtext so nothing trailing can be mis-parsed.
    # Last stage keeps its hold frames; others are clipped to exactly their length.
    $outFrames = if ($isLast) { $sf + $holdFrames } else { $sf }
    $tpad = if ($isLast) { ",tpad=stop_mode=clone:stop_duration=$HoldDur" } else { "" }

    Write-Host "  Stage $($i+1)/$N  --  $($s.label)  ($($s.desc))..."
    if ($NoBox) {
        # Identical captions to the gradient version (accent bar + drop-shadow text) —
        # ONLY the backdrop gradient is removed, nothing else changed.
        $cap = @(
            "drawbox=x=46:y=ih-150:w=8:h=122:color=$($s.color):t=fill",
            "drawtext=fontfile=font_bold.ttf:fontsize=34:fontcolor=$($s.color):shadowx=2:shadowy=2:x=72:y=h-150:text=$header",
            "drawtext=fontfile=font_reg.ttf:fontsize=46:fontcolor=white:shadowx=2:shadowy=2:x=72:y=h-106:text=$($s.desc)",
            "drawtext=fontfile=font_reg.ttf:fontsize=29:fontcolor=0xEAEAEA:shadowx=1:shadowy=1:x=72:y=h-50:text=$($s.note)"
        ) -join ','
        & ffmpeg @(
            '-y', '-loglevel', 'warning', '-framerate', '30', '-start_number', "$startNum",
            '-i', 'frames/%04d.png', '-frames:v', "$outFrames",
            '-vf', "$cap$tpad",
            '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', $stageFile
        )
    } else {
        # Caption ON TOP of the overlaid gradient: colour accent bar + size hierarchy.
        $cap = @(
            "drawbox=x=46:y=ih-150:w=8:h=122:color=$($s.color):t=fill",
            "drawtext=fontfile=font_bold.ttf:fontsize=34:fontcolor=$($s.color):shadowx=2:shadowy=2:x=72:y=h-150:text=$header",
            "drawtext=fontfile=font_reg.ttf:fontsize=46:fontcolor=white:shadowx=2:shadowy=2:x=72:y=h-106:text=$($s.desc)",
            "drawtext=fontfile=font_reg.ttf:fontsize=29:fontcolor=0xEAEAEA:shadowx=1:shadowy=1:x=72:y=h-50:text=$($s.note)"
        ) -join ','
        # Last stage clones its final frame for the hold (tpad on the frames BEFORE overlay).
        if ($isLast) {
            $fc = "[0:v]tpad=stop_mode=clone:stop_duration=$HoldDur[m];[m][1:v]overlay=0:H-h,$cap[out]"
        } else {
            $fc = "[0:v][1:v]overlay=0:H-h,$cap[out]"
        }
        & ffmpeg @(
            '-y', '-loglevel', 'warning', '-framerate', '30', '-start_number', "$startNum",
            '-i', 'frames/%04d.png', '-loop', '1', '-i', 'lt_grad.png',
            '-filter_complex', $fc, '-map', '[out]', '-frames:v', "$outFrames",
            '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', $stageFile
        )
    }
    $startNum += $sf
}

# ── 5. Concatenate intro + stages with cross-fades (linear: ends on lit) ──────
$suffix = ''
if ($Font.ToLower() -ne 'bahnschrift') { $suffix += "_$($Font.ToLower())" }
if ($NoBox) { $suffix += '_nobox' }
$finalVideo = Join-Path $OutDir "pipeline_demo$suffix.mp4"
$inputs     = @($introOut) + $stageFiles

# Per-clip durations -> generic cumulative xfade offsets (handles intro + hold +
# the half-length visibility clips).
$durs = @($IntroDur)
for ($i = 0; $i -lt $N; $i++) {
    $d = (StageFrames $stages[$i]) / 30.0
    if ($i -eq $N - 1) { $d += $HoldDur }
    $durs += $d
}

Write-Host ""
Write-Host "  Concatenating with $XfadeDur s cross-fades..."

$xfadeParts = @()
$prevLabel  = '[0:v]'
$timeline   = $durs[0]
for ($k = 1; $k -lt $inputs.Count; $k++) {
    $offset   = '{0:F3}' -f ($timeline - $XfadeDur)
    $outLabel = if ($k -eq $inputs.Count - 1) { '[vout]' } else { "[vx$k]" }
    $xfadeParts += "${prevLabel}[$($k):v]xfade=transition=fade:duration=${XfadeDur}:offset=${offset}${outLabel}"
    $prevLabel = $outLabel
    $timeline  = $timeline - $XfadeDur + $durs[$k]
}
$xfadeFilter = $xfadeParts -join ';'

$ffArgs = @('-y', '-loglevel', 'warning')
foreach ($f in $inputs) { $ffArgs += '-i', $f }
$ffArgs += '-filter_complex', $xfadeFilter
$ffArgs += '-map', '[vout]', '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18'
$ffArgs += $finalVideo

& ffmpeg @ffArgs

Write-Host ""
if (Test-Path $finalVideo) {
    Write-Host "Done!  ->  $finalVideo"
} else {
    # Fallback: plain concat (still intro -> stages -> lit, no x-fades)
    Write-Warning "xfade concat failed -- falling back to simple concat..."
    $concatFile  = Join-Path $OutDir 'concat.txt'
    $concatLines = $inputs | ForEach-Object { "file '$($_ -replace '\\','/')'" }
    [System.IO.File]::WriteAllLines($concatFile, $concatLines,
        [System.Text.UTF8Encoding]::new($false))
    & ffmpeg @('-y', '-loglevel', 'warning',
               '-f', 'concat', '-safe', '0', '-i', $concatFile,
               '-c', 'copy', $finalVideo)
    if (Test-Path $finalVideo) { Write-Host "Done (no xfade)  ->  $finalVideo" }
    else { Write-Error "Both methods failed. Clips are in $OutDir" }
}

Pop-Location

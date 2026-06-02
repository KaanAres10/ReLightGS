# combine_demo.ps1 — stitch the pipeline video + a "Fast Visual Experiment" title card +
# the light-experiment demo into one file (full_demo.mp4).
#
# Flow:  pipeline  --(Xfade dissolve)-->  black title card  --(card fades fully to black)-->  light demo
#
# Re-run this after tweaking either source video (e.g. .\run_video.ps1 -NoCapture -Font segoe,
# or regenerating light_demo.mp4 via the viewer's --light-demo). Defaults match the current setup.
#
#   .\combine_demo.ps1                       # Segoe pipeline + light demo -> video_output\full_demo.mp4
#   .\combine_demo.ps1 -CardText "My Title"  # different card text
#   .\combine_demo.ps1 -Pipeline ...\pipeline_demo.mp4 -Font bahnschrift
param(
    [string]$Root      = "C:\Users\aresk\Desktop\ReLightGS-Vulkan",
    [string]$Pipeline  = "",   # default: <Root>\video_output\pipeline_demo_segoe.mp4
    [string]$LightDemo = "",   # default: <Root>\light_output\light_demo.mp4
    [string]$OutFile   = "",   # default: <Root>\video_output\full_demo.mp4
    [string]$CardText  = "Fast Visual Experiment",
    [float] $CardDur   = 2.6,  # title-card length (s)
    [float] $Xfade     = 0.6,  # dissolve / fade duration (s)
    [string]$Font      = "segoe"  # card title font: segoe | bahnschrift | centurygothic | arial
)

if (-not $Pipeline)  { $Pipeline  = Join-Path $Root 'video_output\pipeline_demo_segoe.mp4' }
if (-not $LightDemo) { $LightDemo = Join-Path $Root 'light_output\light_demo.mp4' }
if (-not $OutFile)   { $OutFile   = Join-Path $Root 'video_output\full_demo.mp4' }
$workDir = Split-Path $OutFile -Parent

foreach ($f in @($Pipeline, $LightDemo)) {
    if (-not (Test-Path $f)) { Write-Error "Missing input: $f"; exit 1 }
}

# Card title font (bold weight) — copied in beside the output as a colon-free relative name.
$fontMap  = @{ segoe='seguisb.ttf'; bahnschrift='bahnschrift.ttf'; centurygothic='gothicb.ttf'; arial='ariblk.ttf' }
$fontFile = $fontMap[$Font.ToLower()]; if (-not $fontFile) { Write-Warning "Unknown -Font '$Font'; using segoe"; $fontFile = 'seguisb.ttf' }
Copy-Item "C:\Windows\Fonts\$fontFile" (Join-Path $workDir 'card_font.ttf') -Force

# Offsets: xfade starts Xfade before the pipeline ends; the card fades out over its last Xfade.
$plDur      = [double](& ffprobe -v error -show_entries format=duration -of csv=p=0 $Pipeline)
$offset     = [math]::Round($plDur - $Xfade, 3)
$cardFadeSt = [math]::Round($CardDur - $Xfade, 3)

Push-Location $workDir

Write-Host "  Building '$CardText' card..."
& ffmpeg @(
    '-y', '-loglevel', 'error',
    '-f', 'lavfi', '-i', "color=c=black:s=1600x1000:r=30:d=$CardDur",
    '-vf', "drawtext=fontfile=card_font.ttf:fontsize=80:fontcolor=white:x=(w-tw)/2:y=(h-th)/2:text=$CardText,fade=t=out:st=$($cardFadeSt):d=$Xfade",
    '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', 'card.mp4'
)

Write-Host "  Stitching pipeline -> card -> light demo (crossfades)..."
# Single-line filtergraph (a multi-line '+' concat would split into separate ffmpeg args).
$fc = "[0:v]setsar=1,fps=30[a];[1:v]setsar=1,fps=30[b];[2:v]setsar=1,fps=30[c];[a][b]xfade=transition=fade:duration=$($Xfade):offset=$($offset)[ab];[ab][c]concat=n=2:v=1[out]"
& ffmpeg @(
    '-y', '-loglevel', 'error',
    '-i', $Pipeline, '-i', 'card.mp4', '-i', $LightDemo,
    '-filter_complex', $fc,
    '-map', '[out]', '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', $OutFile
)

Pop-Location

if (Test-Path $OutFile) {
    $d = & ffprobe -v error -show_entries format=duration -of csv=p=0 $OutFile
    Write-Host "Done!  ->  $OutFile  ($([math]::Round([double]$d,1)) s)"
} else {
    Write-Error "Combine failed."
}

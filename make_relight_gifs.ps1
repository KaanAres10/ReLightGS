# make_relight_gifs.ps1
# Builds the relight orbit GIFs / MP4s (lego, armadillo, ficus, hotdog) from batch-eval renders.
#
#   .\make_relight_gifs.ps1                                  # evaluation_figures_hdr, city, sky background
#   .\make_relight_gifs.ps1 -Root evaluation_figures_hdr -Env night -Variant relight_white_bg
#
# Expects <Root>\<scene>\<Variant>\<Env>\r_0.png .. r_199.png, e.g. rendered with
#   3dgs_viewer.exe data\<scene>\<scene>.ply --eval-json datasets\TensoIR\<scene>\transforms_test.json
#     --eval-envmap ...\<env>.hdr --eval-mode relight --eval-preset evaluation\lego_eval_preset_labels_hdr.json
#     --eval-out <Root>
# Outputs go to <Root>\ (same layout as the older evaluation\relight_sky_city_* files):
#   <Variant>_<Env>_grid2x2.mp4 (1600x1600, 24 fps), _grid2x2_30fps.mp4, _grid2x2_24fps.gif (720x720),
#   _4x1_{15,24,30}fps.gif (1440x360), _all.mp4 (800x800, the four scenes one after another).

param(
    [string]$Root    = "evaluation_figures_hdr",
    [string]$Env     = "city",
    [string]$Variant = "relight_sky"
)

$SCENES = @("lego", "armadillo", "ficus", "hotdog")
$LABELS = @("Lego", "Armadillo", "Ficus", "Hotdog")
$FONT   = "C\:/Windows/Fonts/consola.ttf"
$prefix = "$Root\${Variant}_$Env"

foreach ($s in $SCENES) {
    if (-not (Test-Path "$Root\$s\$Variant\$Env\r_0.png")) { Write-Error "Missing renders: $Root\$s\$Variant\$Env"; exit 1 }
}

# One input per scene; per-scene scale + label; $tile = output tile size in px.
function Inputs([int]$fps) {
    $a = @()
    foreach ($s in $SCENES) { $a += @("-framerate", "$fps", "-start_number", "0", "-i", "$Root\$s\$Variant\$Env\r_%d.png") }
    return $a
}
function Labelled([int]$tile) {
    $fs = [int]($tile * 0.05)
    $f = @()
    for ($i = 0; $i -lt 4; $i++) {
        $f += "[${i}:v]scale=${tile}:${tile}:flags=lanczos,drawtext=fontfile='$FONT':text='$($LABELS[$i])':x=6:y=6:fontsize=${fs}:fontcolor=white:box=1:boxcolor=black@0.65:boxborderw=4[v$i]"
    }
    return ($f -join ";")
}
$GRID  = "[v0][v1][v2][v3]xstack=inputs=4:layout=0_0|w0_0|0_h0|w0_h0"
$STRIP = "[v0][v1][v2][v3]hstack=inputs=4"
$GIF   = "split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=bayer:bayer_scale=5"
$X264  = @("-c:v", "libx264", "-crf", "16", "-preset", "slow", "-pix_fmt", "yuv420p")

Write-Host "grid 2x2 mp4 (24 / 30 fps)" -ForegroundColor Cyan
& ffmpeg -v error -y @(Inputs 24) -filter_complex "$(Labelled 800);$GRID" @X264 "${prefix}_grid2x2.mp4"
& ffmpeg -v error -y @(Inputs 30) -filter_complex "$(Labelled 800);$GRID" @X264 "${prefix}_grid2x2_30fps.mp4"

Write-Host "grid 2x2 gif (720x720, 24 fps)" -ForegroundColor Cyan
& ffmpeg -v error -y @(Inputs 24) -filter_complex "$(Labelled 360);$GRID,$GIF" "${prefix}_grid2x2_24fps.gif"

Write-Host "4x1 strip gifs (1440x360, 15 / 24 / 30 fps)" -ForegroundColor Cyan
foreach ($fps in 15, 24, 30) {
    & ffmpeg -v error -y @(Inputs 30) -filter_complex "$(Labelled 360);$STRIP,fps=$fps,$GIF" "${prefix}_4x1_${fps}fps.gif"
}

Write-Host "all scenes in sequence mp4 (800x800, 24 fps)" -ForegroundColor Cyan
& ffmpeg -v error -y @(Inputs 24) -filter_complex "$(Labelled 800);[v0][v1][v2][v3]concat=n=4:v=1:a=0" @X264 "${prefix}_all.mp4"

Get-ChildItem "${prefix}_*" | Select-Object Name, @{n = "MB"; e = { [math]::Round($_.Length / 1MB, 1) } }

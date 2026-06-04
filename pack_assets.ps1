<#
.SYNOPSIS
    Package pretrained 3DGS scenes (+ label/AO binaries) into per-scene zips
    ready to upload to Zenodo (or any host).

.DESCRIPTION
    For each scene it bundles ONLY the files an end user needs to run the
    renderer:
        data\<scene>\<scene>.ply                  (trained Gaussians)
        data\<scene>\<scene>.ply.labels.raw.bin   (active per-Gaussian material cache, if present)

    Excluded on purpose:
      * `autolabel\`                    huge intermediate segmentation render dumps
      * `<scene>.ply.labels.bin`        stale/unused smoothed cache (no code reads it)
      * `<scene>.ply.label_captures.bin`  tiny labeling-debug records (GUI viz only)
      * `ao\gaussian_ssao.bin`          baked AO (not needed)

    NOTE: the renderer loads `<scene>.ply.labels.raw.bin` at startup for
    materials - that is the cache to ship, NOT `<scene>.ply.labels.bin`.

    Each zip stores paths relative to the repo root (e.g. `data/garden/garden.ply`),
    so a user just extracts it at the repo root and the scene lands in the right
    place. One zip per scene lets people download only the scenes they want.

.PARAMETER Scenes
    Which scenes to pack. Default: the set shared on Zenodo.

.PARAMETER OutDir
    Where to write the .zip files. Default: .\assets_upload

.EXAMPLE
    .\pack_assets.ps1
.EXAMPLE
    .\pack_assets.ps1 -Scenes lego,garden -OutDir D:\upload
#>

param(
    [string[]] $Scenes = @('lego', 'armadillo', 'ficus', 'hotdog', 'garden', 'bike', 'kitchen'),
    [string]   $OutDir = (Join-Path $PSScriptRoot 'assets_upload')
)

$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
Set-Location $repoRoot
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem | Out-Null
$level = [System.IO.Compression.CompressionLevel]::Fastest   # .ply is float binary; fast > small

# Candidate files per scene (relative to repo root). Missing ones are skipped.
function SceneFiles($s) {
    @(
        "data\$s\$s.ply",
        "data\$s\$s.ply.labels.raw.bin"
    )
}

$grand = 0
foreach ($s in $Scenes) {
    $files = SceneFiles $s | Where-Object { Test-Path $_ }
    if (-not $files) { Write-Warning "No shippable files found for '$s' - skipping."; continue }

    $zipPath = Join-Path $OutDir "$s.zip"
    if (Test-Path $zipPath) { Remove-Item $zipPath -Force }

    $zip = [System.IO.Compression.ZipFile]::Open($zipPath, 'Create')
    try {
        foreach ($f in $files) {
            $entry = ($f -replace '\\', '/')   # store with forward slashes + repo-relative path
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Resolve-Path $f).Path, $entry, $level) | Out-Null
        }
    } finally {
        $zip.Dispose()
    }

    $mb = [math]::Round((Get-Item $zipPath).Length / 1MB, 1)
    $grand += $mb
    Write-Host ("  [packed] {0,-12} {1,8} MB   ({2} file(s))" -f "$s.zip", $mb, $files.Count) -ForegroundColor Green
}

Write-Host ("`nDone. {0} zip(s) in {1}  (~{2} MB total)." -f $Scenes.Count, $OutDir, [math]::Round($grand,0)) -ForegroundColor Cyan
Write-Host @'

Next steps (Zenodo):
  1. Sign in at https://zenodo.org (GitHub / ORCID login works).
  2. New upload -> drag the .zip files from the output folder above.
  3. Fill metadata (title, authors, license, description); link the GitHub repo.
  4. Publish -> Zenodo mints a DOI and a record id.
  5. Each file is then downloadable at:
        https://zenodo.org/records/<RECORD_ID>/files/<scene>.zip?download=1
  6. Put <RECORD_ID> into fetch_assets.ps1 so `fetch_assets.ps1 -What scenes`
     can download + extract them automatically.
'@ -ForegroundColor DarkGray

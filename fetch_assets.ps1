<#
.SYNOPSIS
    Download the heavyweight assets that are NOT stored in git: the pretrained
    3DGS scenes, the DMS material model, and (optionally) the TensoIR dataset.

.DESCRIPTION
    The repository's .gitignore excludes every large/binary asset (*.ply, the
    data/ and datasets/ folders, …). This script fetches the ones that have
    stable public download URLs so you don't have to do it by hand.

    What it can fetch automatically:
      * Pretrained 3DGS scenes (.ply + .labels.raw.bin) from a Zenodo record -
        downloaded, unzipped into data\<scene>\, then the .zip is deleted.
      * DMS material model (Apple ml-dms-dataset) -> tools\DMS46_v1.pt.
      * TensoIR synthetic dataset + environment maps (relighting evaluation).

.PARAMETER What
    Which asset group(s) to fetch. One or more of:
        scenes        pretrained 3DGS scene zips from Zenodo (auto-unzipped)
        dms           DMS material model -> tools\DMS46_v1.pt
        tensoir       TensoIR dataset + envmaps (evaluation)
        all           all of the above
    Default: scenes

.PARAMETER Scenes
    Optional filter for "-What scenes": scene names to fetch (without .zip),
    e.g. -Scenes lego,garden. Empty = every scene zip on the Zenodo record.

.EXAMPLE
    .\fetch_assets.ps1 -What all
.EXAMPLE
    .\fetch_assets.ps1 -What scenes
.EXAMPLE
    .\fetch_assets.ps1 -What scenes -Scenes lego,garden
#>

param(
    [ValidateSet('scenes', 'dms', 'tensoir', 'all')]
    [string[]] $What = @('scenes'),

    [string[]] $Scenes = @()   # optional filter for -What scenes (names without .zip)
)

$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
Set-Location $repoRoot

# Zenodo record id hosting the pretrained scene zips (produced by pack_assets.ps1).
# Record: https://zenodo.org/records/20517483  (DOI 10.5281/zenodo.20517483)
$ZenodoRecord = '20517483'

$want = @{ tensoir = ($What -contains 'tensoir' -or $What -contains 'all')
           scenes  = ($What -contains 'scenes'  -or $What -contains 'all')
           dms     = ($What -contains 'dms'     -or $What -contains 'all') }

function Write-Step($m) { Write-Host "`n=== $m ===" -ForegroundColor Cyan }

function Get-File($url, $dest) {
    if (Test-Path $dest) {
        Write-Host ("  [skip] {0} (already present)" -f (Split-Path $dest -Leaf)) -ForegroundColor DarkGray
        return
    }
    New-Item -ItemType Directory -Force -Path (Split-Path $dest -Parent) | Out-Null
    Write-Host ("  [get ] {0}" -f (Split-Path $dest -Leaf)) -ForegroundColor Yellow
    # curl.exe ships with Windows 10/11 and is far faster + shows progress for big files.
    if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        curl.exe -L --fail -o $dest $url
    } else {
        Invoke-WebRequest -Uri $url -OutFile $dest
    }
}

# ---------------------------------------------------------------------------
# TensoIR evaluation dataset
# ---------------------------------------------------------------------------
if ($want.tensoir) {
    Write-Step 'TensoIR dataset + environment maps'
    Write-Host @'
  Two manual downloads (large, multi-GB - not auto-fetched):

    A. Ground-truth scenes (lego / armadillo / ficus / hotdog), per-scene zips:
         https://zenodo.org/records/7880113
    B. Relighting environment maps (bridge / city / fireplace / forest / night):
         https://drive.google.com/file/d/10WLc4zk2idf4xGb6nPL43OXTTHvAXSR3/view
       (the env maps are NOT on the Zenodo record - they are this archive)

  Extract so the tree looks like:
         datasets\TensoIR\lego\transforms_test.json   (+ test images)
         datasets\TensoIR\armadillo\ ...   ficus\ ...   hotdog\ ...
         datasets\TensoIR\high_res_envmaps_2k\bridge.hdr  (city, fireplace, forest, night)
         datasets\TensoIR\high_res_envmaps_1k\*.hdr        (used by run_eval_all.ps1)

  Then run the evaluation:  .\run_eval.ps1   (lego)   or   .\run_eval_all.ps1
'@ -ForegroundColor DarkGray

    # Best-effort: open both pages so the user can grab the files.
    Start-Process 'https://zenodo.org/records/7880113'
    Start-Process 'https://drive.google.com/file/d/10WLc4zk2idf4xGb6nPL43OXTTHvAXSR3/view'
}

# ---------------------------------------------------------------------------
# Pretrained 3DGS scenes (.ply + .labels.raw.bin) hosted on Zenodo
# ---------------------------------------------------------------------------
if ($want.scenes) {
    Write-Step 'Pretrained 3DGS scenes (Zenodo)'

    if ([string]::IsNullOrWhiteSpace($ZenodoRecord) -or $ZenodoRecord -eq '<RECORD_ID>') {
        Write-Warning @'
No Zenodo record id configured yet. After you run pack_assets.ps1, upload the
zips and PUBLISH the record, edit fetch_assets.ps1 and set:
    $ZenodoRecord = '<the number from your record URL>'
then re-run:  .\fetch_assets.ps1 -What scenes
'@
    } else {
        $api = "https://zenodo.org/api/records/$ZenodoRecord"
        Write-Host "  Querying $api"
        $resp = $null
        try { $resp = Invoke-RestMethod -Uri $api -Headers @{ Accept = 'application/json' } }
        catch { Write-Warning "Could not query Zenodo record ${ZenodoRecord}: $($_.Exception.Message)" }

        if ($resp -and $resp.files) {
            # Classic Zenodo: files is an array with .key + .links.self
            $entries = foreach ($f in $resp.files) {
                $key = if ($f.key) { $f.key } elseif ($f.filename) { $f.filename } else { $null }
                if (-not $key) { continue }
                $url = if ($f.links -and $f.links.self) { $f.links.self }
                       else { "https://zenodo.org/records/$ZenodoRecord/files/$($key)?download=1" }
                [pscustomobject]@{ key = $key; url = $url }
            }

            $zips = $entries | Where-Object { $_.key -like '*.zip' }
            if ($Scenes.Count) {
                $wanted = $Scenes | ForEach-Object { "$($_).zip" }
                $zips = $zips | Where-Object { $wanted -contains $_.key }
            }

            if (-not $zips) {
                Write-Warning 'No matching scene zips found on the record.'
            } else {
                $tmp = Join-Path $repoRoot 'assets_download'
                New-Item -ItemType Directory -Force -Path $tmp | Out-Null
                foreach ($z in $zips) {
                    $zipPath = Join-Path $tmp $z.key
                    try {
                        if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
                        Get-File $z.url $zipPath
                        if (-not (Test-Path $zipPath) -or (Get-Item $zipPath).Length -eq 0) {
                            throw 'download failed (no file)'
                        }
                        Write-Host ("  [unzip] {0} -> data\" -f $z.key) -ForegroundColor Yellow
                        # Zips store data/<scene>/... so extract at the repo root.
                        Expand-Archive -Path $zipPath -DestinationPath $repoRoot -Force
                        Remove-Item $zipPath -Force      # keep the unzipped files, drop the .zip
                        Write-Host ("  [done ] {0} extracted (zip removed)" -f $z.key) -ForegroundColor Green
                    } catch {
                        Write-Warning ("  Failed on {0}: {1}" -f $z.key, $_.Exception.Message)
                    }
                }
                Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
            }
        } elseif ($resp) {
            Write-Warning "Record $ZenodoRecord returned no files (is it published?)."
        }
    }
}

# ---------------------------------------------------------------------------
# DMS material model (Apple ml-dms-dataset) -> tools\DMS46_v1.pt
# ---------------------------------------------------------------------------
if ($want.dms) {
    Write-Step 'DMS material model (Apple ml-dms-dataset)'
    $dmsTarget = Join-Path $repoRoot 'tools\DMS46_v1.pt'
    if (Test-Path $dmsTarget) {
        Write-Host '  [skip] tools\DMS46_v1.pt already present' -ForegroundColor DarkGray
    } else {
        $tmp     = Join-Path $repoRoot 'assets_download'
        $zip     = Join-Path $tmp 'dms46_v1.zip'
        $extract = Join-Path $tmp 'dms46_v1'
        try {
            New-Item -ItemType Directory -Force -Path $tmp | Out-Null
            if (Test-Path $zip)     { Remove-Item $zip -Force }
            if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
            Get-File 'https://docs-assets.developer.apple.com/ml-research/datasets/dms/dms46_v1.zip' $zip
            if (-not (Test-Path $zip) -or (Get-Item $zip).Length -eq 0) { throw 'download failed (no file)' }
            Expand-Archive -Path $zip -DestinationPath $extract -Force
            # Find the .pt checkpoint inside the archive and place it at tools\DMS46_v1.pt
            $pt = Get-ChildItem -Path $extract -Recurse -Filter '*.pt' | Select-Object -First 1
            if (-not $pt) { throw 'no .pt checkpoint found in dms46_v1.zip' }
            Copy-Item $pt.FullName $dmsTarget -Force
            Write-Host '  [done ] tools\DMS46_v1.pt' -ForegroundColor Green
        } catch {
            Write-Warning ("  DMS model fetch failed: {0}" -f $_.Exception.Message)
        } finally {
            Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

Write-Host "`nDone." -ForegroundColor Green

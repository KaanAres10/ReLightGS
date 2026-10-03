# Per-Gaussian upper-clamp validation ablation

Four scenes × five environments × ten held-out validation views, at 800×800.
All SH bands (mask 15), exposure 1.0, semantic materials. Only `hdr_gaussian_upper_clamp` changes.
Scored with the existing GSIR-compatible val evaluator (`evaluate.eval_relight`, split `val`), not GS-IR's own scripts.
The final albedo clamp remains enabled. Normals were not evaluated. Test results and the paper are unchanged.
Deltas are cap off minus cap on: positive PSNR/SSIM and negative LPIPS favor cap off.
Means give equal weight to each scene/environment pair (all contain ten frames).

Baseline rebuilt-vs-original pixel parity: passed on all ten lego/bridge views.

## Overall

| Group | PSNR on | PSNR off | Δ PSNR | SSIM on | SSIM off | Δ SSIM | LPIPS on | LPIPS off | Δ LPIPS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| All 200 views | 26.5745 | 26.5629 | -0.0116 | 0.9043 | 0.9042 | -0.0001 | 0.0878 | 0.0879 | +0.0001 |

## Per scene

| Group | PSNR on | PSNR off | Δ PSNR | SSIM on | SSIM off | Δ SSIM | LPIPS on | LPIPS off | Δ LPIPS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| lego | 25.4374 | 25.4301 | -0.0073 | 0.8716 | 0.8715 | -0.0002 | 0.0995 | 0.0997 | +0.0002 |
| armadillo | 31.3298 | 31.3281 | -0.0016 | 0.9401 | 0.9401 | -0.0000 | 0.0676 | 0.0676 | +0.0000 |
| ficus | 25.4762 | 25.4748 | -0.0014 | 0.8972 | 0.8972 | -0.0000 | 0.0689 | 0.0690 | +0.0000 |
| hotdog | 24.0547 | 24.0186 | -0.0361 | 0.9082 | 0.9079 | -0.0003 | 0.1153 | 0.1155 | +0.0002 |

## Per environment

| Group | PSNR on | PSNR off | Δ PSNR | SSIM on | SSIM off | Δ SSIM | LPIPS on | LPIPS off | Δ LPIPS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| bridge | 24.9134 | 24.9045 | -0.0089 | 0.8913 | 0.8911 | -0.0002 | 0.0944 | 0.0945 | +0.0001 |
| city | 23.2627 | 23.2642 | +0.0015 | 0.8976 | 0.8976 | +0.0000 | 0.0874 | 0.0875 | +0.0000 |
| fireplace | 28.6620 | 28.6299 | -0.0321 | 0.8979 | 0.8978 | -0.0002 | 0.0940 | 0.0940 | +0.0000 |
| forest | 26.2579 | 26.2638 | +0.0059 | 0.9157 | 0.9156 | -0.0002 | 0.0829 | 0.0831 | +0.0002 |
| night | 29.7764 | 29.7521 | -0.0244 | 0.9189 | 0.9188 | -0.0001 | 0.0805 | 0.0806 | +0.0001 |

## Per scene and environment

| Group | PSNR on | PSNR off | Δ PSNR | SSIM on | SSIM off | Δ SSIM | LPIPS on | LPIPS off | Δ LPIPS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| lego / bridge | 22.7728 | 22.7719 | -0.0009 | 0.8503 | 0.8501 | -0.0002 | 0.1073 | 0.1075 | +0.0002 |
| lego / city | 22.1666 | 22.1709 | +0.0043 | 0.8653 | 0.8652 | -0.0001 | 0.0915 | 0.0917 | +0.0001 |
| lego / fireplace | 29.2377 | 29.2188 | -0.0189 | 0.8664 | 0.8662 | -0.0002 | 0.1145 | 0.1146 | +0.0001 |
| lego / forest | 24.3772 | 24.3823 | +0.0051 | 0.8880 | 0.8878 | -0.0002 | 0.0882 | 0.0885 | +0.0003 |
| lego / night | 28.6325 | 28.6066 | -0.0259 | 0.8883 | 0.8881 | -0.0002 | 0.0960 | 0.0962 | +0.0002 |
| armadillo / bridge | 30.9366 | 30.9345 | -0.0021 | 0.9346 | 0.9345 | -0.0000 | 0.0678 | 0.0679 | +0.0000 |
| armadillo / city | 27.9659 | 27.9641 | -0.0018 | 0.9349 | 0.9349 | -0.0000 | 0.0634 | 0.0635 | +0.0000 |
| armadillo / fireplace | 31.8177 | 31.8172 | -0.0004 | 0.9311 | 0.9311 | -0.0000 | 0.0726 | 0.0726 | +0.0000 |
| armadillo / forest | 32.1196 | 32.1177 | -0.0019 | 0.9517 | 0.9517 | -0.0000 | 0.0655 | 0.0656 | +0.0000 |
| armadillo / night | 33.8091 | 33.8072 | -0.0020 | 0.9483 | 0.9483 | -0.0000 | 0.0687 | 0.0687 | +0.0000 |
| ficus / bridge | 24.8102 | 24.8071 | -0.0031 | 0.8908 | 0.8908 | -0.0000 | 0.0692 | 0.0692 | +0.0001 |
| ficus / city | 21.7589 | 21.7586 | -0.0003 | 0.8877 | 0.8877 | +0.0000 | 0.0696 | 0.0696 | +0.0000 |
| ficus / fireplace | 25.8624 | 25.8620 | -0.0004 | 0.8969 | 0.8969 | -0.0000 | 0.0742 | 0.0742 | +0.0000 |
| ficus / forest | 25.9434 | 25.9423 | -0.0011 | 0.9037 | 0.9037 | -0.0000 | 0.0647 | 0.0647 | +0.0000 |
| ficus / night | 29.0059 | 29.0040 | -0.0019 | 0.9069 | 0.9069 | -0.0000 | 0.0670 | 0.0670 | +0.0000 |
| hotdog / bridge | 21.1341 | 21.1045 | -0.0295 | 0.8896 | 0.8891 | -0.0005 | 0.1331 | 0.1334 | +0.0003 |
| hotdog / city | 21.1594 | 21.1632 | +0.0038 | 0.9026 | 0.9028 | +0.0002 | 0.1252 | 0.1251 | -0.0001 |
| hotdog / fireplace | 27.7303 | 27.6217 | -0.1086 | 0.8974 | 0.8968 | -0.0005 | 0.1147 | 0.1148 | +0.0000 |
| hotdog / forest | 22.5914 | 22.6129 | +0.0215 | 0.9195 | 0.9191 | -0.0004 | 0.1131 | 0.1137 | +0.0006 |
| hotdog / night | 27.6582 | 27.5906 | -0.0676 | 0.9320 | 0.9317 | -0.0003 | 0.0904 | 0.0906 | +0.0002 |

Full presets, source/executable hashes, asset provenance, commands, rendered-image hashes and metric hashes are in `manifest.json`.
The runner was updated to score remaining groups in fresh subprocesses to release memory. Previously completed metrics were retained; evaluator code and metric definitions were unchanged. The update and existing job keys are recorded in `runner_history` in the manifest.

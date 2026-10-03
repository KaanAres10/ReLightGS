Folder / preset names were renamed on 2026-09-26 after exposure 1.0 was chosen as the method.
The run logs still print the preset and root names used at run time:
  run time name                     -> current name                        config
  lego_eval_preset_*_hdr_exp1.json  -> lego_eval_preset_*_hdr.json         linear HDR, per-Gaussian, exposure 1.0 (METHOD)
  lego_eval_preset_*_hdr.json       -> lego_eval_preset_*_hdr_valexp.json  linear HDR, per-Gaussian, exposure 1.5 (val-calibrated ablation)
  evaluation_hdr_*_exp1\            -> evaluation_hdr_*\
  evaluation_hdr_*\                 -> evaluation_hdr_*_valexp\

2026-09-27: material model changed to the glTF convention (no per-label diffuse weight).
  evaluation_hdr_*_weighted\  = previous method (label diffuse weight on), presets *_hdr_weighted.json
  evaluation_hdr_*\           = current method, presets *_hdr.json

2026-09-28: foliage diffuse transmission dropped from the method (neutral on TensoIR test,
darkened dense foliage and mislabelled surfaces on garden).
  evaluation_hdr_labels\               = current method (no weight, no transmission). Metrics only:
                                         its renders were deleted to save disk. hotdog\metrics_normal.json
                                         was copied from the transmission run (GS-IR normal_eval hit a RAM
                                         error; normals do not depend on the material model, identical MAE
                                         in every run).
  evaluation_hdr_labels_transmission\  = same + foliage transmission, preset *_hdr_transmission.json
  evaluation_hdr_uniform\              = unchanged (transmission is always off under the uniform material)

Paper figure images for the final method: linear HDR colour pipeline, per-Gaussian
linearization, exposure 1.0, glTF material convention (decoded colour = diffuse
reflectance, no per-label diffuse weight), diffuse transmission for foliage (0.5),
label materials, 2k envmaps. Same filenames as ..\ so only the image folder changes
in the paper. Test metrics for this configuration: evaluation_hdr_labels\
(PSNR 26.76, SSIM 0.904, LPIPS 0.085, normal MAE 4.78).

Re-rendered (ours):
  RelightGS_lego_{city,night}.png    lego test view 190, white background
  RelightGS_ficus_{city,night}.png   ficus test view 130, white background
  RelightGS_{lego,ficus,armadillo}_normal.png
      test views 190 / 130 / 110, transparent background. Normals do not depend on the
      colour pipeline or material model; these match the originals except for 1-21
      pixels off by 1/255.
  city.png, night.png
      2k envmap thumbnails through the method's display transform
      (exposure 1.0, clip to [0,1], sRGB encode). The originals were clipped
      without sRGB encoding, which displays them too dark.

Copied unchanged (not ours): GT_*.png, TensoIR_*.png, GS-IR_*.png

Not included: Pipeline.png (designed diagram; kept as is).
The old relit images in ..\ were rendered with the 1k envmaps (legacy pipeline).
..\hdr_options\ holds the other variants shown during the design decision
(previous method with label diffuse weight, exposure 1.5 calibration, no weight).
_preview_comparison.png is a review sheet only (not a paper figure).

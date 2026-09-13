# Dot Clear — Phosphor Dot v3.3

Author: Roc-Y (Bilibili: 脑浆油条). Copyright (C) 2022-2023 Roc-Y.

The shader is adapted from `shaders/shaders_glsl/phosphor-dot v3.3/Dot-clear.glslp`
and its `color-adjust.glsl`, `phosphor-dot.glsl`, and `rgb-offset.glsl` passes in
[the author's v3.3.zip](https://drive.google.com/file/d/1q1i_7KoAuyBFaZ-HKQ6RiFbQo5FK_KPS/view).
The author links this download folder from
[their shader release video](https://www.bilibili.com/video/BV1PkkwBDEhi/).

## Original notice

> The following core algorithms are original, and anyone is prohibited from using them to obtain commercial benefits without the formal permission of the author.
>
> 声明：以下核心算法为独创，任何人未经书面允许，不得用于获取商业利益。

This notice is retained in `res/shaders/dot-clear-f.txt`; that third-party
shader is not relicensed under the framework's GPL notice.

## Adaptation

- Preserve preset overrides: gamma 2.2, dot scale X/Y 1.1, dot opacity 0.7.
- Preserve referenced shader defaults: black level 2 IRE, exposure 1, color
  temperature +1000 K with luminance preservation, pitch X/Y 1, multi-sampling,
  zero linear blur, bloom, RGB offset and curvature.
- Fold color adjustment into sampling, including the original sRGB8 intermediate
  quantization, so older OpenGL ES devices do not need an sRGB framebuffer.
- Render at 3x source resolution. The original RGB-offset pass is an identity
  operation at this integer scale and these defaults, so it is omitted.
- Replace the original zero-blur division by zero with explicit pixel-center
  sampling, simplify the dot-ratio math for equal X/Y scales, and always write
  opaque alpha. Use the framework's existing display scaler afterward.
- This is an integrated fixed preset, not a general RetroArch preset loader.
  At other display scales, dot geometry and resampling can differ from
  RetroArch's viewport-sized output and bicubic stretch pass.

The shader validation script compiles and renders this preset on GLSL 100,
300 es and 330 and checks the dot output against a CPU reference at 3x.

# AGES Post

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Post-processing extras for URP: auto exposure, local exposure, cinematic depth
of field, convolution bloom and lens flares.

## What runs today

| Feature | Settings | Library maths | GPU passes |
|---|---|---|---|
| Exposure (manual and histogram) | yes | ported | yes |
| Local exposure | yes | curve ported | yes (bilateral method) |
| Depth of field | yes | circle of confusion and aperture ported | yes (gather: setup, coc tiles, ring gather, post-filter, recombine) |
| Convolution bloom | yes | transform size ported | yes (GPU FFT, kernel split into spike and spread) |
| Lens flares | yes | ghost placement ported | yes (computed round aperture) |

Depth of field and convolution bloom have synthetic-image checks that run on the GPU
(`Tools > AGES > Post > Run Validators`) and demo-scene image checks.

Not taken yet in depth of field: scatter sprites for very bright highlights, swirl, barrel and
anamorphic squeeze shaping of the bokeh (the settings exist and reach the shader constants). Bloom
works at a reduced resolution on large views (the transform buffers are kept under about 100 MB).
Without a kernel image, bloom uses a built-in kernel.

## Set up

1. Build the native library.
2. **Tools > AGES > Post > Add Renderer Feature**.
3. **GameObject > AGES > Post > Post Volume**, then enable the effects you want
   in the volume profile.
4. Turn off URP's own exposure-like controls if they fight the result. The
   camera needs post processing enabled.

## Validate

`Ages.Post.Editor.AgesPostValidators.RunAll`
(**Tools > AGES > Post > Run Validators**).

## Limits

- One histogram sample per 2x2 pixels, uniform metering, no meter mask and no
  exposure compensation curve.
- No XR (single-pass instanced) support.

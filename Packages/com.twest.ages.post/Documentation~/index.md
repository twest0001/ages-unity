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
| Depth of field | yes | circle of confusion and aperture ported | none |
| Convolution bloom | yes | transform size ported | none |
| Lens flares | yes | ghost placement ported | yes (computed round aperture) |

Nothing in this package has been compiled for the GPU or run in Unity yet.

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

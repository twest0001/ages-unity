# Kernel maths

One kernel `tg_<op>` per node op, in `Shaders/Unity/`. All write every pixel of the dispatch rectangle; pixel row 0 is
v = 0 (bottom). Inputs that are not connected are constants; single-channel textures read as `(r, r, r, 1)`.
Angles are degrees (as UE).

| Kernel | Result |
|---|---|
| constant | the colour |
| import / upload | the source resampled with wrap / the staging texel |
| gradient | linear `frac((dot(p, d) + 0.5) * repeat)`, radial `frac(saturate(2 * length(p)) * repeat)`, angular `frac((atan2 - rotation) / 2pi * repeat)` |
| checker, stripes, bricks | cells of `uv * tiles`; colour A where `x + y` is even; stripe where `frac < width`; brick where the gap is clear, ramped by bevel |
| shape | our signed distances (disc, box, regular polygon, ring), smoothstep over softness |
| noise | our PCG-hashed periodic value, gradient or cell noise, fBm normalised by the amplitude sum |
| math | add, subtract, multiply, divide `a / (b + 0.0001)`, min, max, `pow(max(a,0), b)`, abs difference, abs, one minus, sqrt, frac, `step(a, b)`, smoothstep |
| lerp, remap, invert, channel_* | the HLSL intrinsic; invert keeps alpha |
| blend | UE: `lerp(bg, mode(bg, fg), saturate(mask.r) * opacity)`; ignore alpha keeps bg alpha; clamp saturates. Screen, soft light, hard light, dodge, burn are ours |
| levels | UE: `pow(saturate((v - low) / (high - low)), log 0.5 / log mid')` then out range; colour is scaled by new luma / old luma; alpha 1 |
| brightness_contrast | UE: `saturate(lerp(0.5 + b, c + b, contrast))`, alpha included |
| hsv | hue shift, saturation and value scale |
| grayscale, threshold, gradient_map, curve_adjust | Rec.709 luma; step (or smoothstep); 1024 x 1 lookup |
| warp | UE directional: `uv + (cos a, sin a) * intensity * mask * 0.1`, clamp addressing |
| blur, directional_blur | gaussian, `sigma = radius_px / 3`, `radius_px = radius * width`; copy below 0.5 px |
| sharpen | `c + (c - mean of 4 neighbours) * amount` |
| edge_detect | UE: Sobel of `length(rgb)` times the centre colour (times our strength) |
| distance | jump flood on the torus; 0 on the shape, 1 at max_distance |
| normal_from_height | UE: `normalize(cross((2,0,(R-L)s), (0,2,(Up-Down)s))) * 0.5 + 0.5`; "Y up" flips green |

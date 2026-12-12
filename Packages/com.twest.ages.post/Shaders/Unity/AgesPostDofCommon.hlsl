// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Circle of confusion from depth and the aperture shape, for the depth of field
// kernels. The model is the library's (dof_coc and dof_depth_blur rows).
#ifndef AGES_POST_DOF_COMMON_INCLUDED
#define AGES_POST_DOF_COMMON_INCLUDED

#define AGES_POST_DOF_TILE 8u

uint dof_frame_index() { return view_frame.x; }

float AgesPostLuma(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

// Device depth to view depth in units, as Unity's _ZBufferParams does it.
float AgesPostLinearDepth(float deviceDepth)
{
    return 1.0f / (view_depth_params.x * deviceDepth + view_depth_params.y);
}

// Signed radius in full-resolution pixels: negative in front of the focal plane.
float AgesPostCocFromDepth(float depth)
{
    depth = max(depth, 1.0e-4f);
    float coc = 0.0f;
    if (dof_coc.y > 0.0f)
        coc = (depth - dof_coc.y) / depth * dof_coc.x;
    const float blur = (1.0f - exp2(-depth * dof_depth_blur.y)) * dof_depth_blur.x;
    const float magnitude = max(abs(coc), blur);
    const float signedRadius = coc < 0.0f ? -magnitude : magnitude;
    return clamp(signedRadius, -dof_coc.z, dof_coc.w);
}

// 1 when p, in units of the blur radius, is inside the aperture shape.
float AgesPostBokehMask(float2 p)
{
    const float shape = dof_aperture.z;
    const float blades = dof_aperture.x;
    const float r = length(p);
    if (shape < 0.5f || blades < 3.0f)
        return saturate((1.0f - r) * 4.0f + 0.5f);
    // Fold the direction into one blade's sector; the edge normal is then along x.
    const float sector = 6.2831853f / blades;
    float a = atan2(p.y, p.x);
    a = a - sector * floor(a / sector + 0.5f);
    const float2 local = r * float2(cos(a), sin(a));
    if (shape < 1.5f)
        return saturate((dof_blades.y - local.x) * 4.0f + 0.5f);
    // Rounded blades: the edge is an arc of radius blade_radius about a centre behind the origin.
    const float arcDistance = length(local + float2(dof_blades.w, 0.0f));
    return saturate((dof_blades.z - arcDistance) * 4.0f + 0.5f);
}

#endif

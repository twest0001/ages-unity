// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Circle of confusion from depth, for the depth of field kernels. The model is
// the library's (dof_coc and dof_depth_blur rows).
#ifndef AGES_POST_DOF_COMMON_INCLUDED
#define AGES_POST_DOF_COMMON_INCLUDED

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

#endif

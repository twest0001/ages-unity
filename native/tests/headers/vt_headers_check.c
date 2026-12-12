/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* Includes the public vt header the way a host would; also compiled as C++. */
#include "ages/ages_vt.h"

int ages_vt_headers_check(void);
int ages_vt_headers_check(void)
{
    return (int)(sizeof(ages_vt_api) + sizeof(ages_vt_gpu_texture) + sizeof(ages_vt_frame_output));
}

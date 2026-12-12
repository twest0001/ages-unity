/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 * Force-included before mikktspace.c (see ages.cmake) so that its allocations go
 * to the host allocator. The upstream files are not edited. The two functions
 * are defined by the system that links MikkTSpace. */
#ifndef AGES_MIKKTSPACE_ALLOC_H
#define AGES_MIKKTSPACE_ALLOC_H

#include <stddef.h>
#include <stdlib.h>

void* ages_geom_mikk_malloc(size_t size);
void ages_geom_mikk_free(void* ptr);

#define malloc(size) ages_geom_mikk_malloc(size)
#define free(ptr) ages_geom_mikk_free(ptr)

#endif

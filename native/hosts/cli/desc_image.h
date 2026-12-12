/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* desc_image.h - a settings or cook-input struct kept as bytes, for scenarios
 * that pass the structs of a system's derived header (epic/include) without
 * including it. A system test writes the images (desc_image_writer.hpp) into
 * scenarios_<sys>_settings.h; the scenario loads one and passes the result as
 * the `const void*` the system's own header asks for. Pointer fields inside an
 * image hold offsets from its start and are listed in `relocs`. 64-bit,
 * little-endian hosts only, like the ABI. Our own code. */
#ifndef AGES_CLI_DESC_IMAGE_H
#define AGES_CLI_DESC_IMAGE_H

#include <stdint.h>
#include <string.h>

typedef struct desc_image {
    const uint64_t* words;   /* the bytes */
    uint32_t size;           /* in bytes, a multiple of 8 */
    uint32_t reloc_count;
    const uint32_t* relocs;  /* byte offsets of the pointer fields */
} desc_image;

/* Copies the image into `out` (at least image->size bytes) and turns its pointer
 * fields into addresses inside `out`. Returns `out`; it stays valid while `out` does. */
static inline const void* desc_image_load(const desc_image* image, uint64_t* out)
{
    unsigned char* base = (unsigned char*)out;
    uint32_t i;
    memcpy(out, image->words, image->size);
    for (i = 0; i < image->reloc_count; ++i) {
        uint64_t offset;
        const void* address;
        memcpy(&offset, base + image->relocs[i], sizeof offset);
        address = base + offset;
        memcpy(base + image->relocs[i], &address, sizeof address);
    }
    return out;
}

#endif /* AGES_CLI_DESC_IMAGE_H */

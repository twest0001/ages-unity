// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Image.h, ImageTypes.h, Mesh.h,
//           MeshBufferSet.h, Layout.h and the kernel entry points of OpImage*.h, OpMesh*.h, OpLayout*.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* In-memory data and kernel signatures: the contract between the VM (track A),
 * the kernels (track B, library ages_custom_ops) and the compiler's constant
 * folding (track E). Internal to the two libraries.
 *
 * Containers are portcore's TArray. Meshes are structure-of-arrays with fixed
 * float formats (UE's flexible FMeshBufferSet formats are converted at the
 * edges). Images are mips tightly packed, largest first.
 *
 * Kernel rules, for every function below:
 *   - inputs are const, the result is written into `out`, which the caller
 *     passes empty and never aliases an input;
 *   - false = invalid input (mismatched sizes or formats) or out of memory;
 *     the kernel logs through Context and leaves `out` unspecified;
 *   - parallel work goes through Context::parallel_for only, and the result
 *     never depends on how it was split;
 *   - no global state, no allocation outside TArray.
 */
#pragma once

#include "CoreMinimal.h"
#include "ages/ages_custom.h"
#include "ages/epic/custom_program.h"

namespace ages {
namespace custom {

struct Context {
    const ages_host_api* host;
    bool parallel;
    /* Serial when !parallel. */
    void parallel_for(uint32_t count, uint32_t grain, ages_range_fn fn, void* user) const
    {
        if (!count) return;
        if (parallel) host->parallel_for(host->user, count, grain, fn, user);
        else fn(user, 0u, count, 0u);
    }
};

/* ---- images ------------------------------------------------------------------- */
struct Image {
    uint16_t width = 0, height = 0;
    uint8_t mips = 0;
    uint8_t format = 0; /* AGES_CUSTOM_FORMAT_* */
    TArray<uint8> data;

    bool empty() const { return width == 0 || height == 0; }
};

/* Bytes per pixel of an uncompressed format, 0 for block formats. */
uint32_t image_bytes_per_pixel(uint8_t format);
uint32_t image_channels(uint8_t format);
uint64_t image_mip_bytes(uint16_t width, uint16_t height, uint8_t format, uint32_t mip);
/* Sizes `out` (uninitialised pixels); false if over the limits. */
bool image_init(Image& out, uint32_t width, uint32_t height, uint32_t mips, uint8_t format);

/* ---- layouts ------------------------------------------------------------------ */
enum BlockFlag : uint32_t { BLOCK_REDUCE_BOTH_AXES = 1, BLOCK_REDUCE_BY_TWO = 2 };
struct Block {
    uint64_t id;
    uint16_t min_x, min_y, size_x, size_y;
    int32_t priority;
    uint32_t flags; /* BlockFlag */
};
struct Layout {
    uint16_t grid_x = 0, grid_y = 0;
    uint32_t strategy = 0;  /* UE EPackStrategy values */
    uint32_t reduction = 0; /* UE EReductionMethod values */
    uint16_t max_x = 0, max_y = 0; /* largest grid a fixed layout may use */
    TArray<Block> blocks;
};

/* ---- meshes -------------------------------------------------------------------- */
struct Morph {
    uint32_t name_id;
    TArray<MorphDelta> deltas;
};
struct Surface {
    uint32_t name_id;
    uint32_t first_index, index_count;
    uint32_t first_vertex, vertex_count;
};
struct Mesh {
    TArray<FVector3f> positions;
    TArray<FVector3f> normals;
    TArray<FVector4f> tangents;
    TArray<FVector4f> colors;
    TArray<FVector2f> uvs[AGES_CUSTOM_MAX_UVS];
    uint32_t influences = 0;
    TArray<uint16> bone_indices;   /* vertices x influences, into `bones` */
    TArray<float> bone_weights;
    TArray<uint32> indices;
    TArray<uint32> vertex_ids;     /* unique per source vertex */
    TArray<uint32> block_ids;      /* empty before prepare_layout */
    TArray<ages_custom_bone> bones;
    TArray<Surface> surfaces;      /* empty = one surface over everything */
    TArray<Morph> morphs;

    uint32_t vertex_count() const { return uint32_t(positions.Num()); }
};

/* ---- image kernels (OpImage*) ----------------------------------------------------- */
/* blend_alpha 255 leaves the base's alpha; LAYER_BINARY_MASK is a hint only. */
bool op_image_layer(const Context&, Image& out, const Image& base, const Image& blended, const Image* mask,
                    uint8_t blend, uint8_t blend_alpha, uint8_t alpha_source_channel, uint8_t flags);
bool op_image_layer_color(const Context&, Image& out, const Image& base, const FVector4f& color, const Image* mask,
                          uint8_t blend, uint8_t blend_alpha, uint8_t alpha_source_channel, uint8_t flags);
bool op_image_pixel_format(const Context&, Image& out, const Image& source, uint8_t format);
/* levels 0 or above the full chain means the full chain. Mips the source already
 * has are kept (never fewer than it has) and only the missing ones are built. */
bool op_image_mipmap(const Context&, Image& out, const Image& source, uint8_t levels, uint8_t filter, uint32_t address_mode);
/* Linear filter. If the source has more than one mip, `out` gets a full mip
 * chain at the new size. */
bool op_image_resize(const Context&, Image& out, const Image& source, uint16_t width, uint16_t height);
bool op_image_compose(const Context&, Image& out, const Image& base, const Image& block, const Image* mask,
                      const Layout& layout, uint64_t block_id);
bool op_image_multi_compose(const Context&, Image& out, const Image& base, const Image& source,
                            const Layout& layout, const Layout& source_layout, const ImageMultiComposeArgs& args);
/* factor spans target_count - 1 equal segments: x = factor * (count - 1),
 * lo = floor(x), hi = ceil(x) (both clamped to the targets), t = x - lo. t below
 * 1e-8 copies lo, above 1 - 1e-8 copies hi; else per byte, with f = uint16(t*255),
 * (lo * (255 - f) + hi * f) / 255. */
bool op_image_interpolate(const Context&, Image& out, const Image* const* targets, uint32_t target_count, float factor);
bool op_image_saturate(const Context&, Image& out, const Image& source, float factor);
bool op_image_luminance(const Context&, Image& out, const Image& source);
bool op_image_swizzle(const Context&, Image& out, uint8_t format, const Image* const* sources, const uint8_t* channels);
bool op_image_color_map(const Context&, Image& out, const Image& base, const Image& mask, const Image& map);
bool op_image_binarise(const Context&, Image& out, const Image& source, float threshold);
bool op_image_plain_color(const Context&, Image& out, const FVector4f& color, uint16_t width, uint16_t height,
                          uint8_t format, uint8_t mips);
bool op_image_crop(const Context&, Image& out, const Image& source, uint16_t x, uint16_t y, uint16_t width, uint16_t height);
bool op_image_patch(const Context&, Image& out, const Image& base, const Image& patch, uint16_t x, uint16_t y);
bool op_image_invert(const Context&, Image& out, const Image& source);
bool image_sample(const Image& source, float u, float v, uint32_t filter, FVector4f& out_color);

/* ---- layout kernels (OpLayout*) --------------------------------------------------- */
bool op_layout_pack(const Context&, Layout& out, const Layout& source);
bool op_layout_merge(const Context&, Layout& out, const Layout& a, const Layout& b);
/* Keeps the blocks that `mesh` uses (UE's layout-from-mesh and remove-blocks in one). */
bool op_layout_remove_blocks(const Context&, Layout& out, const Layout& source, const Mesh& mesh);

/* ---- mesh kernels (OpMesh*) --------------------------------------------------------- */
bool op_mesh_prepare_layout(const Context&, Mesh& out, const Mesh& source, const Layout& layout,
                            const MeshPrepareLayoutArgs& args);
bool op_mesh_apply_layout(const Context&, Mesh& out, const Mesh& source, const Layout& layout, uint32_t channel);
bool op_mesh_morph(const Context&, Mesh& out, const Mesh& base, uint32_t name_id, float factor);
/* Appends: base's vertices and indices come first and keep their order, then
 * added's (indices offset by base's vertex count). Bones are united by name_id
 * (base's order first) and added's bone indices remapped. An attribute present
 * on one side only is filled with defaults on the other. */
bool op_mesh_merge(const Context&, Mesh& out, const Mesh& base, const Mesh& added);
bool op_mesh_mask_clip_mesh(const Context&, Mesh& out_mask, const Mesh& source, const Mesh& clip);
bool op_mesh_mask_diff(const Context&, Mesh& out_mask, const Mesh& source, const Mesh& fragment);
bool op_mesh_remove_mask(const Context&, Mesh& out, const Mesh& source, const Mesh& mask, uint32_t cull);
bool op_mesh_clip_with_mesh(const Context&, Mesh& out, const Mesh& source, const Mesh& clip, uint32_t cull);
bool op_mesh_difference(const Context&, Mesh& out, const Mesh& base, const Mesh& target);
bool op_mesh_format(const Context&, Mesh& out, const Mesh& source, const Mesh& format, uint32_t flags);
/* block_count 0 keeps every block of the layout channel. */
bool op_mesh_extract_blocks(const Context&, Mesh& out, const Mesh& source, uint32_t channel,
                            const uint64_t* block_ids, uint32_t block_count);
bool op_mesh_transform(const Context&, Mesh& out, const Mesh& source, const float* matrix16);

} // namespace custom
} // namespace ages

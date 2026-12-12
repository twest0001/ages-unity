// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Operations.h (operation list and argument layouts),
//           Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Model.h (FProgram: constant tables, states, parameters)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* The compiled model: the contract between ages_customc (writes it, track E)
 * and ages_custom (validates and runs it, track A). Internal to the two
 * libraries: hosts see opaque bytes. Little-endian; every struct is written
 * with memcpy and has no implicit padding.
 *
 * Blob = ages_asset_header (magic AGES_ASSET_CUSTOM_MODEL, version
 *        CUSTOM_MODEL_VERSION)
 *      + ModelHeader
 *      + the sections it names, each 8-byte aligned, offsets from blob start.
 *
 * Program: SEC_OP_OFFSETS is uint32[op_count]; entry i is the byte offset of op
 * i inside SEC_CODE. Op 0 is NONE and means "no input". An op is a uint16 OpType
 * followed by the argument struct its type names below. Every input address of
 * op i is < i, so the program is acyclic and one pass validates it.
 */
#pragma once

#include <stdint.h>
#include "ages/ages_custom.h"

namespace ages {
namespace custom {

constexpr uint32_t CUSTOM_MODEL_VERSION = 1u;
constexpr uint32_t MAX_SWITCH_CASES = 1024u;
constexpr uint32_t MAX_INTERPOLATE = 6u;
constexpr uint32_t NO_INDEX = 0xffffffffu;

using Address = uint32_t; /* op index; 0 = none */

/* The static type of an op's result. */
enum class DataType : uint8_t {
    None = 0, Bool, Int, Scalar, Color, Image, Layout, Mesh, Surface, Lod, Component, Object
};

/* Values are stable within CUSTOM_MODEL_VERSION; append only. The comment names
 * the argument struct. Ops marked M2/M3 fail with AGES_CUSTOM_ERR_UNSUPPORTED_OP
 * until ported. */
enum class OpType : uint16_t {
    None = 0,
    /* values */
    BoolConstant = 1,       /* ConstantArgs: value is 0/1 */
    BoolParameter = 2,      /* ParameterArgs */
    BoolEqualIntConst = 3,  /* EqualConstArgs */
    BoolAnd = 4,            /* BinaryArgs */
    BoolOr = 5,             /* BinaryArgs */
    BoolNot = 6,            /* UnaryArgs */
    IntConstant = 10,       /* ConstantArgs */
    IntParameter = 11,      /* ParameterArgs */
    ScalarConstant = 20,    /* ScalarConstantArgs */
    ScalarParameter = 21,   /* ParameterArgs */
    ScalarArithmetic = 22,  /* ArithmeticArgs */
    ScalarCurve = 23,       /* M3 */
    ColorConstant = 30,     /* ColorConstantArgs */
    ColorParameter = 31,    /* ParameterArgs */
    ColorSampleImage = 32,  /* ColorSampleImageArgs */
    ColorSwizzle = 33,      /* ColorSwizzleArgs */
    ColorFromScalars = 34,  /* ColorFromScalarsArgs */
    ColorArithmetic = 35,   /* ArithmeticArgs */
    ColorLinearToSrgb = 36, /* UnaryArgs */

    /* flow, for every data type: the op header's result type says which */
    Conditional = 50,       /* ConditionalArgs */
    Switch = 51,            /* SwitchArgs, then case_count x SwitchCase */

    /* images */
    ImageConstant = 100,    /* ConstantArgs: index into SEC_IMAGES */
    ImageParameter = 101,   /* ParameterArgs (M2) */
    ImageLayer = 102,       /* ImageLayerArgs */
    ImageLayerColor = 103,  /* ImageLayerArgs: blended is a Color */
    ImagePixelFormat = 104, /* ImagePixelFormatArgs */
    ImageMipmap = 105,      /* ImageMipmapArgs */
    ImageResize = 106,      /* ImageResizeArgs */
    ImageResizeLike = 107,  /* BinaryArgs: a = source, b = size source */
    ImageResizeRel = 108,   /* ImageResizeRelArgs */
    ImageBlankLayout = 109, /* ImageBlankLayoutArgs */
    ImageCompose = 110,     /* ImageComposeArgs */
    ImageMultiCompose = 111,/* ImageMultiComposeArgs */
    ImageInterpolate = 112, /* ImageInterpolateArgs */
    ImageSaturate = 113,    /* BinaryArgs: a = base, b = factor */
    ImageLuminance = 114,   /* UnaryArgs */
    ImageSwizzle = 115,     /* ImageSwizzleArgs */
    ImageColorMap = 116,    /* ImageColorMapArgs */
    ImageBinarise = 117,    /* BinaryArgs: a = base, b = threshold */
    ImagePlainColor = 118,  /* ImagePlainColorArgs */
    ImageCrop = 119,        /* ImageCropArgs */
    ImagePatch = 120,       /* ImagePatchArgs */
    ImageInvert = 121,      /* UnaryArgs */
    ImageRasterMesh = 130,  /* M2 */
    ImageMakeGrowMap = 131, /* M2 */
    ImageDisplace = 132,    /* M2 */
    ImageTransform = 133,   /* M2 */
    ImageNormalComposite = 134, /* M2 */

    /* layouts */
    LayoutConstant = 200,   /* ConstantArgs: index into SEC_LAYOUTS */
    LayoutPack = 201,       /* UnaryArgs */
    LayoutMerge = 202,      /* BinaryArgs */
    LayoutRemoveBlocks = 203, /* BinaryArgs: a = layout, b = mesh */
    LayoutFromMesh = 204,   /* LayoutFromMeshArgs */

    /* meshes */
    MeshConstant = 300,     /* MeshConstantArgs */
    MeshApplyLayout = 301,  /* MeshApplyLayoutArgs */
    MeshPrepareLayout = 302,/* MeshPrepareLayoutArgs */
    MeshDifference = 303,   /* BinaryArgs (compiler: builds morphs) */
    MeshMorph = 304,        /* MeshMorphArgs */
    MeshMerge = 305,        /* MeshMergeArgs */
    MeshMaskClipMesh = 306, /* BinaryArgs: a = source, b = clip */
    MeshMaskClipUvMask = 307, /* M2 */
    MeshMaskDiff = 308,     /* BinaryArgs: a = source, b = fragment */
    MeshRemoveMask = 309,   /* MeshRemoveMaskArgs */
    MeshFormat = 310,       /* MeshFormatArgs */
    MeshExtractLayoutBlock = 311, /* MeshExtractBlockArgs */
    MeshTransform = 312,    /* MeshTransformArgs */
    MeshClipMorphPlane = 313, /* M2 */
    MeshClipWithMesh = 314, /* MeshClipArgs */
    MeshApplyPose = 315,    /* M3 */
    MeshBindShape = 316,    /* M3 */
    MeshApplyShape = 317,   /* M3 */
    MeshClipDeform = 318,   /* M3 */

    /* assembly (replaces UE's skeletal-mesh and instance ops) */
    SurfaceNew = 400,       /* SurfaceNewArgs, then value_count x SurfaceValueRef */
    LodNew = 401,           /* ListArgs, then count x Address (Surface) */
    ComponentNew = 402,     /* ListArgs (name_id used), then count x Address (Lod, finest first) */
    ObjectNew = 403         /* ListArgs, then count x Address (Component) */
};

/* ---- argument structs ------------------------------------------------------- */
struct OpHeader { uint16_t type; uint8_t result; /* DataType */ uint8_t _pad; };

struct ConstantArgs { uint32_t value; };
struct ScalarConstantArgs { float value; };
struct ColorConstantArgs { float value[4]; };
struct ParameterArgs { uint32_t param; };
struct EqualConstArgs { Address value; int32_t constant; };
struct UnaryArgs { Address a; };
struct BinaryArgs { Address a, b; };
struct ArithmeticArgs { Address a, b; uint32_t operation; /* AGES_CUSTOMC_ARITH_* values */ };
struct ConditionalArgs { Address condition, yes, no; };
struct SwitchArgs { Address variable, def; uint32_t case_count; };
struct SwitchCase { int32_t condition; Address at; }; /* sorted by condition */
struct ColorSampleImageArgs { Address image, x, y; uint32_t filter; };
struct ColorSwizzleArgs { uint8_t channel[4]; Address source[4]; };
struct ColorFromScalarsArgs { Address v[4]; };

enum ImageLayerFlags : uint8_t {
    LAYER_BINARY_MASK = 1, LAYER_APPLY_TO_ALPHA = 2, LAYER_MASK_FROM_BLENDED = 4,
    LAYER_BASE_RGB_FROM_ALPHA = 8, LAYER_BLENDED_RGB_FROM_ALPHA = 16
};
struct ImageLayerArgs {
    Address base, mask, blended;
    uint8_t blend, blend_alpha; /* AGES_CUSTOMC_BLEND_* values */
    uint8_t alpha_source_channel, flags;
};
struct ImagePixelFormatArgs { Address source; uint8_t format, format_if_alpha; uint16_t _pad; };
struct ImageMipmapArgs { Address source; uint8_t levels, block_levels, only_tail, filter; uint32_t address_mode; };
struct ImageResizeArgs { Address source; uint16_t size[2]; };
struct ImageResizeRelArgs { Address source; float factor[2]; };
struct ImageBlankLayoutArgs { Address layout; uint16_t block_size[2]; uint8_t format, generate_mipmaps, mipmap_count, _pad; };
struct ImageComposeArgs { Address layout, base, block_image, mask; uint32_t block_id_lo, block_id_hi; };
struct ImageMultiComposeArgs {
    Address layout, source_layout, base, source;
    uint16_t block_px[2]; uint16_t source_size[2];
};
struct ImageInterpolateArgs { Address factor; Address targets[MAX_INTERPOLATE]; };
struct ImageSwizzleArgs { uint8_t format, _pad[3]; uint8_t channel[4]; Address source[4]; };
struct ImageColorMapArgs { Address base, mask, map; };
struct ImagePlainColorArgs { Address color; uint16_t size[2]; uint8_t format, lods; uint16_t _pad; };
struct ImageCropArgs { Address source; uint16_t min[2], size[2]; };
struct ImagePatchArgs { Address base, patch; uint16_t min[2]; };

struct LayoutFromMeshArgs { Address mesh; uint32_t channel; };
struct MeshConstantArgs { uint32_t mesh; uint32_t skeleton; /* NO_INDEX = none */ };
struct MeshApplyLayoutArgs { Address mesh, layout; uint32_t channel; };
struct MeshPrepareLayoutArgs {
    Address mesh, layout;
    uint8_t channel, absolute_block_ids, normalize_uvs, clamp_islands, all_vertices_in_block, _pad[3];
};
struct MeshMorphArgs { uint32_t name_id; Address base, factor; };
struct MeshMergeArgs { Address base, added; };
struct MeshRemoveMaskArgs { Address source, mask; uint32_t cull; /* faces removed when: 0 all, 1 any vertex is masked */ };
struct MeshFormatArgs { Address source, format; uint32_t flags; };
struct MeshExtractBlockArgs { Address mesh; uint32_t channel, block_count; /* then block_count x uint32 id pairs */ };
struct MeshTransformArgs { Address source; float matrix[16]; /* column-major, column vectors */ };
struct MeshClipArgs { Address source, clip; uint32_t cull; };

struct SurfaceNewArgs {
    Address mesh; uint32_t name_id;
    uint32_t material_lo, material_hi; /* host material id */
    uint32_t value_count;
};
struct SurfaceValueRef { uint32_t name_id; int32_t type; /* AGES_CUSTOM_VALUE_* */ Address at; };
struct ListArgs { uint32_t name_id; uint32_t count; };

/* ---- sections ----------------------------------------------------------------- */
enum Section : uint32_t {
    SEC_CODE = 0,       /* bytes */
    SEC_OP_OFFSETS,     /* uint32[op_count] */
    SEC_STATES,         /* StateRec[] */
    SEC_STATE_PARAMS,   /* uint32 parameter indices */
    SEC_PARAMS,         /* ParamRec[] */
    SEC_OPTIONS,        /* ages_custom_option[] */
    SEC_IMAGES,         /* ImageRec[] */
    SEC_IMAGE_DATA,     /* bytes */
    SEC_MESHES,         /* MeshRec[] */
    SEC_MESH_DATA,      /* bytes: streams at the offsets in MeshRec */
    SEC_LAYOUTS,        /* LayoutRec[] */
    SEC_BLOCKS,         /* BlockRec[] */
    SEC_SKELETONS,      /* SkeletonRec[] */
    SEC_BONES,          /* ages_custom_bone[] */
    SEC_MORPHS,         /* MorphRec[] */
    SEC_MORPH_DATA,     /* MorphDelta[] */
    SEC_COUNT
};
struct SectionRef { uint64_t offset, size; };
struct ModelHeader {
    uint32_t op_count, root; /* root is an ObjectNew op */
    uint32_t component_count, state_count;
    SectionRef sections[SEC_COUNT];
};
struct StateRec { uint32_t name_id, first_param, param_count, _pad; char name[AGES_CUSTOM_NAME_SIZE]; };
struct ParamRec {
    uint32_t name_id; int32_t type; uint32_t first_option, option_count;
    float min_value, max_value; ages_custom_value default_value;
    char name[AGES_CUSTOM_NAME_SIZE];
};
struct ImageRec {
    uint64_t data_offset, data_size; /* in SEC_IMAGE_DATA; mips tightly packed, largest first */
    uint16_t width, height; uint8_t mips, format; uint16_t flags;
};
/* A stream with offset 0 and bit clear in `streams` is absent. */
enum MeshStream : uint32_t {
    STREAM_POSITIONS = 0, STREAM_NORMALS, STREAM_TANGENTS, STREAM_COLORS,
    STREAM_UV0, STREAM_UV1, STREAM_UV2, STREAM_UV3,
    STREAM_BONE_INDICES, STREAM_BONE_WEIGHTS, STREAM_INDICES,
    STREAM_VERTEX_IDS, /* uint32 stable ids, used by morphs, masks and difference */
    STREAM_BLOCK_IDS,  /* uint32 per vertex, after PrepareLayout */
    STREAM_COUNT
};
struct MeshRec {
    uint32_t vertex_count, index_count, influences, streams /* bit per MeshStream */;
    uint32_t skeleton, first_morph, morph_count, _pad;
    uint64_t offset[STREAM_COUNT]; /* in SEC_MESH_DATA */
};
struct LayoutRec { uint32_t grid[2]; uint32_t first_block, block_count, strategy, reduction, max_grid[2]; };
struct BlockRec { uint32_t id_lo, id_hi; uint16_t min[2], size[2]; int32_t priority; uint32_t flags; };
struct SkeletonRec { uint32_t first_bone, bone_count; };
struct MorphDelta { uint32_t vertex_id; float position[3]; float normal[3]; };
struct MorphRec { uint32_t name_id, delta_count; uint64_t first_delta; /* in SEC_MORPH_DATA */ };

static_assert(sizeof(OpHeader) == 4, "op header");
static_assert(sizeof(ImageLayerArgs) == 16, "ImageLayerArgs");
static_assert(sizeof(MeshPrepareLayoutArgs) == 16, "MeshPrepareLayoutArgs");
static_assert(sizeof(ModelHeader) == 16 + SEC_COUNT * 16, "ModelHeader");
static_assert(sizeof(StateRec) == 80, "StateRec");
static_assert(sizeof(ParamRec) == 120, "ParamRec");
static_assert(sizeof(ImageRec) == 24, "ImageRec");
static_assert(sizeof(MeshRec) == 32 + STREAM_COUNT * 8, "MeshRec");
static_assert(sizeof(LayoutRec) == 32, "LayoutRec");
static_assert(sizeof(BlockRec) == 24, "BlockRec");
static_assert(sizeof(MorphDelta) == 28, "MorphDelta");
static_assert(sizeof(MorphRec) == 16, "MorphRec");

} // namespace custom
} // namespace ages

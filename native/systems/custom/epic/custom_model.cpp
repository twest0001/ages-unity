// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/Model.cpp, Operations.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Loads a model blob. The blob is untrusted: everything the VM indexes, sizes
 * or recurses on is checked here, once. */
#include "ages/epic/custom_vm.h"

namespace ages {
namespace custom {
namespace {

bool reject(const ages_host_api* host, const char* why)
{
    host->log(host->user, AGES_LOG_ERROR, "custom", why);
    return false;
}

uint64_t fnv1a64(const uint8_t* p, uint64_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (uint64_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

/* Fixed argument bytes of an op, or -1 for an op this build does not know. Known
 * but unported ops (M2/M3) are also -1: the VM then never sees them. */
int64_t fixed_args(OpType t)
{
    switch (t) {
    case OpType::None: return 0;
    case OpType::BoolConstant:
    case OpType::IntConstant:
    case OpType::ImageConstant:
    case OpType::LayoutConstant: return sizeof(ConstantArgs);
    case OpType::ScalarConstant: return sizeof(ScalarConstantArgs);
    case OpType::ColorConstant: return sizeof(ColorConstantArgs);
    case OpType::BoolParameter:
    case OpType::IntParameter:
    case OpType::ScalarParameter:
    case OpType::ColorParameter: return sizeof(ParameterArgs);
    case OpType::BoolEqualIntConst: return sizeof(EqualConstArgs);
    case OpType::BoolNot:
    case OpType::ColorLinearToSrgb:
    case OpType::ImageLuminance:
    case OpType::ImageInvert:
    case OpType::LayoutPack: return sizeof(UnaryArgs);
    case OpType::BoolAnd:
    case OpType::BoolOr:
    case OpType::ImageResizeLike:
    case OpType::ImageSaturate:
    case OpType::ImageBinarise:
    case OpType::LayoutMerge:
    case OpType::LayoutRemoveBlocks:
    case OpType::MeshDifference:
    case OpType::MeshMaskClipMesh:
    case OpType::MeshMaskDiff: return sizeof(BinaryArgs);
    case OpType::ScalarArithmetic:
    case OpType::ColorArithmetic: return sizeof(ArithmeticArgs);
    case OpType::ColorSampleImage: return sizeof(ColorSampleImageArgs);
    case OpType::ColorSwizzle: return sizeof(ColorSwizzleArgs);
    case OpType::ColorFromScalars: return sizeof(ColorFromScalarsArgs);
    case OpType::Conditional: return sizeof(ConditionalArgs);
    case OpType::Switch: return sizeof(SwitchArgs);
    case OpType::ImageLayer:
    case OpType::ImageLayerColor: return sizeof(ImageLayerArgs);
    case OpType::ImagePixelFormat: return sizeof(ImagePixelFormatArgs);
    case OpType::ImageMipmap: return sizeof(ImageMipmapArgs);
    case OpType::ImageResize: return sizeof(ImageResizeArgs);
    case OpType::ImageResizeRel: return sizeof(ImageResizeRelArgs);
    case OpType::ImageBlankLayout: return sizeof(ImageBlankLayoutArgs);
    case OpType::ImageCompose: return sizeof(ImageComposeArgs);
    case OpType::ImageMultiCompose: return sizeof(ImageMultiComposeArgs);
    case OpType::ImageInterpolate: return sizeof(ImageInterpolateArgs);
    case OpType::ImageSwizzle: return sizeof(ImageSwizzleArgs);
    case OpType::ImageColorMap: return sizeof(ImageColorMapArgs);
    case OpType::ImagePlainColor: return sizeof(ImagePlainColorArgs);
    case OpType::ImageCrop: return sizeof(ImageCropArgs);
    case OpType::ImagePatch: return sizeof(ImagePatchArgs);
    case OpType::MeshConstant: return sizeof(MeshConstantArgs);
    case OpType::MeshApplyLayout: return sizeof(MeshApplyLayoutArgs);
    case OpType::MeshPrepareLayout: return sizeof(MeshPrepareLayoutArgs);
    case OpType::MeshMorph: return sizeof(MeshMorphArgs);
    case OpType::MeshMerge: return sizeof(MeshMergeArgs);
    case OpType::MeshRemoveMask: return sizeof(MeshRemoveMaskArgs);
    case OpType::MeshFormat: return sizeof(MeshFormatArgs);
    case OpType::MeshExtractLayoutBlock: return sizeof(MeshExtractBlockArgs);
    case OpType::MeshTransform: return sizeof(MeshTransformArgs);
    case OpType::MeshClipWithMesh: return sizeof(MeshClipArgs);
    case OpType::SurfaceNew: return sizeof(SurfaceNewArgs);
    case OpType::LodNew:
    case OpType::ComponentNew:
    case OpType::ObjectNew: return sizeof(ListArgs);
    default: return -1;
    }
}

DataType type_of(const Model& m, Address a) { return a ? DataType(m.op_header(a).result) : DataType::None; }

/* Input `a` of op `at` is absent or an earlier op producing `t`. */
bool ok(const Model& m, Address at, Address a, DataType t) { return !a || (a < at && type_of(m, a) == t); }

bool check_op(const Model& m, Address at, uint64_t length, const uint64_t* counts)
{
    const OpType t = OpType(m.op_header(at).type);
    const DataType r = DataType(m.op_header(at).result);
    using D = DataType;
    auto in = [&](Address a, D want) { return ok(m, at, a, want); };
    auto word = [](const uint8_t* p, uint64_t i) { uint32_t v; memcpy(&v, p + 4u * i, 4); return v; };
    const uint64_t tail = length - sizeof(OpHeader) - uint64_t(fixed_args(t));

    switch (t) {
    case OpType::None: return r == D::None;
    case OpType::BoolConstant: return r == D::Bool;
    case OpType::IntConstant: return r == D::Int;
    case OpType::ScalarConstant: return r == D::Scalar;
    case OpType::ColorConstant: return r == D::Color;
    case OpType::ImageConstant: return r == D::Image && m.args<ConstantArgs>(at).value < counts[SEC_IMAGES];
    case OpType::LayoutConstant: return r == D::Layout && m.args<ConstantArgs>(at).value < counts[SEC_LAYOUTS];
    case OpType::BoolParameter:
    case OpType::IntParameter:
    case OpType::ScalarParameter:
    case OpType::ColorParameter: {
        const uint32_t p = m.args<ParameterArgs>(at).param;
        if (p >= counts[SEC_PARAMS]) return false;
        const int32_t pt = m.params()[p].type;
        if (t == OpType::BoolParameter) return r == D::Bool && pt == AGES_CUSTOM_PARAM_BOOL;
        if (t == OpType::IntParameter) return r == D::Int && pt == AGES_CUSTOM_PARAM_ENUM;
        if (t == OpType::ScalarParameter) return r == D::Scalar && pt == AGES_CUSTOM_PARAM_SCALAR;
        return r == D::Color && pt == AGES_CUSTOM_PARAM_COLOR;
    }
    case OpType::BoolEqualIntConst: return r == D::Bool && in(m.args<EqualConstArgs>(at).value, D::Int);
    case OpType::BoolNot: return r == D::Bool && in(m.args<UnaryArgs>(at).a, D::Bool);
    case OpType::BoolAnd:
    case OpType::BoolOr: { const auto a = m.args<BinaryArgs>(at); return r == D::Bool && in(a.a, D::Bool) && in(a.b, D::Bool); }
    case OpType::ScalarArithmetic: { const auto a = m.args<ArithmeticArgs>(at); return r == D::Scalar && in(a.a, D::Scalar) && in(a.b, D::Scalar); }
    case OpType::ColorArithmetic: { const auto a = m.args<ArithmeticArgs>(at); return r == D::Color && in(a.a, D::Color) && in(a.b, D::Color); }
    case OpType::ColorSampleImage: {
        const auto a = m.args<ColorSampleImageArgs>(at);
        return r == D::Color && in(a.image, D::Image) && in(a.x, D::Scalar) && in(a.y, D::Scalar);
    }
    case OpType::ColorSwizzle: {
        const auto a = m.args<ColorSwizzleArgs>(at);
        for (int i = 0; i < 4; ++i)
            if (a.channel[i] > 3 || !in(a.source[i], D::Color)) return false;
        return r == D::Color;
    }
    case OpType::ColorFromScalars: {
        const auto a = m.args<ColorFromScalarsArgs>(at);
        for (Address s : a.v)
            if (!in(s, D::Scalar)) return false;
        return r == D::Color;
    }
    case OpType::ColorLinearToSrgb: return r == D::Color && in(m.args<UnaryArgs>(at).a, D::Color);
    case OpType::Conditional: {
        const auto a = m.args<ConditionalArgs>(at);
        return in(a.condition, D::Bool) && in(a.yes, r) && in(a.no, r);
    }
    case OpType::Switch: {
        const auto a = m.args<SwitchArgs>(at);
        if (a.case_count > MAX_SWITCH_CASES || tail < uint64_t(a.case_count) * sizeof(SwitchCase)) return false;
        const uint8_t* p = m.tail<SwitchArgs>(at);
        for (uint32_t i = 0; i < a.case_count; ++i) {
            SwitchCase c;
            memcpy(&c, p + i * sizeof c, sizeof c);
            if (!in(c.at, r)) return false;
        }
        return in(a.variable, D::Int) && in(a.def, r);
    }
    case OpType::ImageLayer: {
        const auto a = m.args<ImageLayerArgs>(at);
        return r == D::Image && in(a.base, D::Image) && in(a.mask, D::Image) && in(a.blended, D::Image);
    }
    case OpType::ImageLayerColor: {
        const auto a = m.args<ImageLayerArgs>(at);
        return r == D::Image && in(a.base, D::Image) && in(a.mask, D::Image) && in(a.blended, D::Color);
    }
    case OpType::ImagePixelFormat: return r == D::Image && in(m.args<ImagePixelFormatArgs>(at).source, D::Image);
    case OpType::ImageMipmap: return r == D::Image && in(m.args<ImageMipmapArgs>(at).source, D::Image);
    case OpType::ImageResize: return r == D::Image && in(m.args<ImageResizeArgs>(at).source, D::Image);
    case OpType::ImageResizeRel: return r == D::Image && in(m.args<ImageResizeRelArgs>(at).source, D::Image);
    case OpType::ImageResizeLike: { const auto a = m.args<BinaryArgs>(at); return r == D::Image && in(a.a, D::Image) && in(a.b, D::Image); }
    case OpType::ImageBlankLayout: return r == D::Image && in(m.args<ImageBlankLayoutArgs>(at).layout, D::Layout);
    case OpType::ImageCompose: {
        const auto a = m.args<ImageComposeArgs>(at);
        return r == D::Image && in(a.layout, D::Layout) && in(a.base, D::Image) && in(a.block_image, D::Image) && in(a.mask, D::Image);
    }
    case OpType::ImageMultiCompose: {
        const auto a = m.args<ImageMultiComposeArgs>(at);
        return r == D::Image && in(a.layout, D::Layout) && in(a.source_layout, D::Layout) && in(a.base, D::Image) && in(a.source, D::Image);
    }
    case OpType::ImageInterpolate: {
        const auto a = m.args<ImageInterpolateArgs>(at);
        for (Address s : a.targets)
            if (!in(s, D::Image)) return false;
        return r == D::Image && in(a.factor, D::Scalar);
    }
    case OpType::ImageSaturate:
    case OpType::ImageBinarise: { const auto a = m.args<BinaryArgs>(at); return r == D::Image && in(a.a, D::Image) && in(a.b, D::Scalar); }
    case OpType::ImageLuminance:
    case OpType::ImageInvert: return r == D::Image && in(m.args<UnaryArgs>(at).a, D::Image);
    case OpType::ImageSwizzle: {
        const auto a = m.args<ImageSwizzleArgs>(at);
        for (int i = 0; i < 4; ++i)
            if (a.channel[i] > 3 || !in(a.source[i], D::Image)) return false;
        return r == D::Image;
    }
    case OpType::ImageColorMap: {
        const auto a = m.args<ImageColorMapArgs>(at);
        return r == D::Image && in(a.base, D::Image) && in(a.mask, D::Image) && in(a.map, D::Image);
    }
    case OpType::ImagePlainColor: return r == D::Image && in(m.args<ImagePlainColorArgs>(at).color, D::Color);
    case OpType::ImageCrop: return r == D::Image && in(m.args<ImageCropArgs>(at).source, D::Image);
    case OpType::ImagePatch: { const auto a = m.args<ImagePatchArgs>(at); return r == D::Image && in(a.base, D::Image) && in(a.patch, D::Image); }
    case OpType::LayoutPack: return r == D::Layout && in(m.args<UnaryArgs>(at).a, D::Layout);
    case OpType::LayoutMerge: { const auto a = m.args<BinaryArgs>(at); return r == D::Layout && in(a.a, D::Layout) && in(a.b, D::Layout); }
    case OpType::LayoutRemoveBlocks: { const auto a = m.args<BinaryArgs>(at); return r == D::Layout && in(a.a, D::Layout) && in(a.b, D::Mesh); }
    case OpType::MeshConstant: {
        const auto a = m.args<MeshConstantArgs>(at);
        return r == D::Mesh && a.mesh < counts[SEC_MESHES] && (a.skeleton == NO_INDEX || a.skeleton < counts[SEC_SKELETONS]);
    }
    case OpType::MeshApplyLayout: { const auto a = m.args<MeshApplyLayoutArgs>(at); return r == D::Mesh && in(a.mesh, D::Mesh) && in(a.layout, D::Layout) && a.channel < AGES_CUSTOM_MAX_UVS; }
    case OpType::MeshPrepareLayout: { const auto a = m.args<MeshPrepareLayoutArgs>(at); return r == D::Mesh && in(a.mesh, D::Mesh) && in(a.layout, D::Layout) && a.channel < AGES_CUSTOM_MAX_UVS; }
    case OpType::MeshMorph: { const auto a = m.args<MeshMorphArgs>(at); return r == D::Mesh && in(a.base, D::Mesh) && in(a.factor, D::Scalar); }
    case OpType::MeshMerge: { const auto a = m.args<MeshMergeArgs>(at); return r == D::Mesh && in(a.base, D::Mesh) && in(a.added, D::Mesh); }
    case OpType::MeshDifference:
    case OpType::MeshMaskClipMesh:
    case OpType::MeshMaskDiff: { const auto a = m.args<BinaryArgs>(at); return r == D::Mesh && in(a.a, D::Mesh) && in(a.b, D::Mesh); }
    case OpType::MeshRemoveMask: { const auto a = m.args<MeshRemoveMaskArgs>(at); return r == D::Mesh && in(a.source, D::Mesh) && in(a.mask, D::Mesh); }
    case OpType::MeshFormat: { const auto a = m.args<MeshFormatArgs>(at); return r == D::Mesh && in(a.source, D::Mesh) && in(a.format, D::Mesh); }
    case OpType::MeshExtractLayoutBlock: {
        const auto a = m.args<MeshExtractBlockArgs>(at);
        return r == D::Mesh && in(a.mesh, D::Mesh) && a.channel < AGES_CUSTOM_MAX_UVS && tail / 8u >= a.block_count;
    }
    case OpType::MeshTransform: return r == D::Mesh && in(m.args<MeshTransformArgs>(at).source, D::Mesh);
    case OpType::MeshClipWithMesh: { const auto a = m.args<MeshClipArgs>(at); return r == D::Mesh && in(a.source, D::Mesh) && in(a.clip, D::Mesh); }
    case OpType::SurfaceNew: {
        const auto a = m.args<SurfaceNewArgs>(at);
        if (r != D::Surface || tail / sizeof(SurfaceValueRef) < a.value_count || !in(a.mesh, D::Mesh)) return false;
        const uint8_t* p = m.tail<SurfaceNewArgs>(at);
        for (uint32_t i = 0; i < a.value_count; ++i) {
            SurfaceValueRef v;
            memcpy(&v, p + i * sizeof v, sizeof v);
            const D want = v.type == AGES_CUSTOM_VALUE_SCALAR ? D::Scalar
                         : v.type == AGES_CUSTOM_VALUE_COLOR  ? D::Color
                         : v.type == AGES_CUSTOM_VALUE_IMAGE  ? D::Image
                                                              : D::None;
            if (want == D::None || !in(v.at, want)) return false;
        }
        return true;
    }
    case OpType::LodNew:
    case OpType::ComponentNew:
    case OpType::ObjectNew: {
        const auto a = m.args<ListArgs>(at);
        const D self = t == OpType::LodNew ? D::Lod : t == OpType::ComponentNew ? D::Component : D::Object;
        const D child = t == OpType::LodNew ? D::Surface : t == OpType::ComponentNew ? D::Lod : D::Component;
        if (r != self || tail / 4u < a.count) return false;
        if (t == OpType::ComponentNew && a.count > AGES_CUSTOM_MAX_LODS) return false;
        const uint8_t* p = m.tail<ListArgs>(at);
        for (uint32_t i = 0; i < a.count; ++i) {
            const Address c = word(p, i);
            if (!c || !in(c, child)) return false;
        }
        return true;
    }
    default: return false;
    }
}

bool check_range(uint64_t first, uint64_t count, uint64_t total) { return first <= total && count <= total - first; }

bool check_records(const Model& m, const uint64_t* counts)
{
    const ParamRec* params = m.params();
    for (uint64_t i = 0; i < counts[SEC_PARAMS]; ++i) {
        const ParamRec& p = params[i];
        if (p.type < AGES_CUSTOM_PARAM_BOOL || p.type > AGES_CUSTOM_PARAM_COLOR) return false;
        if (p.default_value.type != p.type || p.name[AGES_CUSTOM_NAME_SIZE - 1] != 0) return false;
        if (!check_range(p.first_option, p.option_count, counts[SEC_OPTIONS])) return false;
    }
    const StateRec* states = m.section<StateRec>(SEC_STATES);
    for (uint64_t i = 0; i < counts[SEC_STATES]; ++i) {
        if (!check_range(states[i].first_param, states[i].param_count, counts[SEC_STATE_PARAMS])) return false;
        if (states[i].name[AGES_CUSTOM_NAME_SIZE - 1] != 0) return false;
    }
    const uint32_t* state_params = m.section<uint32_t>(SEC_STATE_PARAMS);
    for (uint64_t i = 0; i < counts[SEC_STATE_PARAMS]; ++i)
        if (state_params[i] >= counts[SEC_PARAMS]) return false;

    const ImageRec* images = m.section<ImageRec>(SEC_IMAGES);
    for (uint64_t i = 0; i < counts[SEC_IMAGES]; ++i) {
        const ImageRec& r = images[i];
        if (!r.width || !r.height || r.width > AGES_CUSTOM_MAX_IMAGE_SIZE || r.height > AGES_CUSTOM_MAX_IMAGE_SIZE) return false;
        if (!r.mips || r.mips > 15 || !image_bytes_per_pixel(r.format)) return false;
        uint64_t bytes = 0;
        for (uint32_t mip = 0; mip < r.mips; ++mip) bytes += image_mip_bytes(r.width, r.height, r.format, mip);
        if (bytes != r.data_size || bytes > 0x7fffffffull) return false;
        if (!check_range(r.data_offset, r.data_size, counts[SEC_IMAGE_DATA])) return false;
    }
    const LayoutRec* layouts = m.section<LayoutRec>(SEC_LAYOUTS);
    for (uint64_t i = 0; i < counts[SEC_LAYOUTS]; ++i)
        if (layouts[i].grid[0] > 0xffff || layouts[i].grid[1] > 0xffff || layouts[i].max_grid[0] > 0xffff ||
            layouts[i].max_grid[1] > 0xffff || layouts[i].strategy > 2 || layouts[i].reduction > 1 ||
            !check_range(layouts[i].first_block, layouts[i].block_count, counts[SEC_BLOCKS]))
            return false;

    const SkeletonRec* skeletons = m.section<SkeletonRec>(SEC_SKELETONS);
    const ages_custom_bone* bones = m.section<ages_custom_bone>(SEC_BONES);
    for (uint64_t i = 0; i < counts[SEC_SKELETONS]; ++i) {
        if (!check_range(skeletons[i].first_bone, skeletons[i].bone_count, counts[SEC_BONES])) return false;
        if (skeletons[i].bone_count > 0xffff) return false;
        for (uint32_t b = 0; b < skeletons[i].bone_count; ++b)
            if (bones[skeletons[i].first_bone + b].parent < -1 || bones[skeletons[i].first_bone + b].parent >= int32_t(b))
                return false;
    }
    const MorphRec* morphs = m.section<MorphRec>(SEC_MORPHS);
    for (uint64_t i = 0; i < counts[SEC_MORPHS]; ++i)
        if (!check_range(morphs[i].first_delta, morphs[i].delta_count, counts[SEC_MORPH_DATA])) return false;

    static const uint32_t stride[STREAM_COUNT] = {12, 12, 16, 16, 8, 8, 8, 8, 2, 4, 4, 4, 4};
    const MeshRec* meshes = m.section<MeshRec>(SEC_MESHES);
    const uint8_t* data = m.section<uint8_t>(SEC_MESH_DATA);
    for (uint64_t i = 0; i < counts[SEC_MESHES]; ++i) {
        const MeshRec& r = meshes[i];
        if (r.vertex_count > (1u << 26) || r.index_count > (1u << 28) || r.index_count % 3) return false;
        if (r.influences != 0 && r.influences != 4 && r.influences != 8) return false;
        if (!check_range(r.first_morph, r.morph_count, counts[SEC_MORPHS])) return false;
        for (uint32_t s = 0; s < STREAM_COUNT; ++s) {
            if (!(r.streams & (1u << s))) continue;
            uint64_t n = r.vertex_count;
            if (s == STREAM_INDICES) n = r.index_count;
            if (s == STREAM_BONE_INDICES || s == STREAM_BONE_WEIGHTS) n *= r.influences;
            if (!check_range(r.offset[s], n * stride[s], counts[SEC_MESH_DATA])) return false;
        }
        const uint32_t need = (r.vertex_count ? 1u << STREAM_POSITIONS : 0u) | (r.index_count ? 1u << STREAM_INDICES : 0u);
        if ((r.streams & need) != need) return false;
        if (r.streams & (1u << STREAM_INDICES)) {
            const uint8_t* p = data + r.offset[STREAM_INDICES];
            for (uint32_t k = 0; k < r.index_count; ++k) {
                uint32_t v;
                memcpy(&v, p + 4ull * k, 4);
                if (v >= r.vertex_count) return false;
            }
        }
    }
    /* Bone indices against skeletons are checked where the pair is known: the
     * VM, when it decodes a MeshConstant. */
    return true;
}

bool check_model(const ages_host_api* host, Model& m, bool* unsupported)
{
    if (m.size < sizeof(ages_asset_header) + sizeof(ModelHeader)) return reject(host, "model: too small");
    ages_asset_header asset;
    memcpy(&asset, m.blob, sizeof asset);
    if (asset.magic != AGES_ASSET_CUSTOM_MODEL || asset.total_size != m.size ||
        asset.version != CUSTOM_MODEL_VERSION || asset.flags) return reject(host, "model: bad header");
    if (asset.content_hash != fnv1a64(m.blob + sizeof asset, m.size - sizeof asset)) return reject(host, "model: hash mismatch");
    m.content_hash = asset.content_hash;
    m.header = reinterpret_cast<const ModelHeader*>(m.blob + sizeof asset);

    static const uint64_t record[SEC_COUNT] = {
        1, 4, sizeof(StateRec), 4, sizeof(ParamRec), sizeof(ages_custom_option), sizeof(ImageRec), 1,
        sizeof(MeshRec), 1, sizeof(LayoutRec), sizeof(BlockRec), sizeof(SkeletonRec), sizeof(ages_custom_bone),
        sizeof(MorphRec), sizeof(MorphDelta)};
    uint64_t counts[SEC_COUNT];
    for (uint32_t s = 0; s < SEC_COUNT; ++s) {
        const SectionRef ref = m.header->sections[s];
        if ((ref.offset & 7u) || !check_range(ref.offset, ref.size, m.size) || ref.size % record[s])
            return reject(host, "model: bad section");
        counts[s] = ref.size / record[s];
    }
    const uint32_t ops = m.header->op_count;
    if (!ops || counts[SEC_OP_OFFSETS] != ops) return reject(host, "model: bad op table");
    if (counts[SEC_PARAMS] > AGES_CUSTOM_MAX_PARAMS) return reject(host, "model: too many parameters");
    if (!counts[SEC_STATES] || counts[SEC_STATES] > AGES_CUSTOM_MAX_STATES || m.header->state_count != counts[SEC_STATES])
        return reject(host, "model: bad states");
    if (!check_records(m, counts)) return reject(host, "model: bad record");

    const uint32_t* offsets = m.section<uint32_t>(SEC_OP_OFFSETS);
    const uint64_t code = counts[SEC_CODE];
    for (uint32_t i = 0; i < ops; ++i) {
        const uint64_t begin = offsets[i];
        const uint64_t end = i + 1 < ops ? offsets[i + 1] : code;
        if (begin >= end || end > code || end - begin < sizeof(OpHeader)) return reject(host, "model: bad op offset");
        const int64_t fixed = fixed_args(OpType(m.op_header(i).type));
        if (fixed < 0) {
            *unsupported = true;
            return reject(host, "model: an operation this build does not have");
        }
        if (end - begin < sizeof(OpHeader) + uint64_t(fixed)) return reject(host, "model: short op");
        if ((i == 0) != (OpType(m.op_header(i).type) == OpType::None)) return reject(host, "model: op 0 must be None");
        if (!check_op(m, i, end - begin, counts)) return reject(host, "model: bad op");
    }
    if (!m.header->root || m.header->root >= ops || OpType(m.op_header(m.header->root).type) != OpType::ObjectNew)
        return reject(host, "model: bad root");
    if (m.header->component_count != m.args<ListArgs>(m.header->root).count) return reject(host, "model: bad component count");
    return true;
}

} // namespace

ages_result model_load(const ages_host_api* host, const void* blob, uint64_t size, Model& out)
{
    out = Model();
    if (!blob || (reinterpret_cast<uintptr_t>(blob) & 7u)) return AGES_ERR_INVALID_ARG;
    out.blob = static_cast<const uint8_t*>(blob);
    out.size = size;
    bool unsupported = false;
    if (!check_model(host, out, &unsupported)) {
        out = Model();
        return unsupported ? AGES_CUSTOM_ERR_UNSUPPORTED_OP : AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

} // namespace custom
} // namespace ages

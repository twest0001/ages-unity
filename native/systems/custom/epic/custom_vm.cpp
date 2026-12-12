// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/CodeRunner.cpp, CodeRunnerBegin.cpp,
//           System.cpp, Instance.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Serial, resumable execution. A stack of (op, stage): stage 0 schedules the
 * inputs, a later stage computes. Conditional and Switch compute their selector
 * first and then schedule only the chosen branch. A result is released when
 * every op that refers to it has consumed it; references from branches that are
 * never taken keep it until the build ends. */
#include <math.h>
#include <new>

#include "ages/epic/custom_vm.h"

namespace ages {
namespace custom {
namespace {

float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; } /* NaN -> 0 */

/* UE's sRGB curve (MutableMath.h), input clamped to [0, 1]. v^(1/2.4) = v^(5/12)
 * is the cube root of v * v^(1/4); sqrt and Newton steps give the same bits on
 * every platform, unlike powf. 16 steps converge for the smallest input here. */
float linear_to_srgb(float v)
{
    v = clamp01(v);
    if (v <= 0.0031308f) return v * 12.92f;
    const double a = double(v) * __builtin_sqrt(__builtin_sqrt(double(v)));
    double y = 1.0;
    for (int i = 0; i < 16; ++i) y = (2.0 * y + a / (y * y)) / 3.0;
    return float(1.055 * y - 0.055);
}

float arithmetic(float a, float b, uint32_t op)
{
    switch (op) {
    case 0: return a + b;
    case 1: return a - b;
    case 2: return a * b;
    case 3: return b != 0.0f ? a / b : 0.0f;
    default: return 0.0f;
    }
}

/* size * factor rounded, at least 1 (NaN too); image_init rejects what is too large. */
uint32_t scaled_size(uint16_t size, float factor)
{
    const float v = float(size) * factor + 0.5f;
    return v >= 1.0f ? (v < 65535.0f ? uint32_t(v) : 65535u) : 1u;
}

uint32_t word_at(const uint8_t* p, uint32_t i) { uint32_t v; memcpy(&v, p + 4u * i, 4); return v; }

uint64_t mesh_bytes(const Mesh& m)
{
    uint64_t n = uint64_t(m.positions.Num()) * 12 + uint64_t(m.normals.Num()) * 12 +
                 uint64_t(m.tangents.Num()) * 16 + uint64_t(m.colors.Num()) * 16 +
                 uint64_t(m.bone_indices.Num()) * 2 + uint64_t(m.bone_weights.Num()) * 4 +
                 uint64_t(m.indices.Num()) * 4 + uint64_t(m.vertex_ids.Num()) * 4 +
                 uint64_t(m.block_ids.Num()) * 4;
    for (const auto& uv : m.uvs) n += uint64_t(uv.Num()) * 8;
    for (const Morph& morph : m.morphs) n += uint64_t(morph.deltas.Num()) * sizeof(MorphDelta);
    return n;
}

template <class T>
void copy_stream(TArray<T>& out, const Model& m, const MeshRec& r, uint32_t stream, uint64_t count)
{
    if (!(r.streams & (1u << stream)) || !count) return;
    out.SetNumUninitialized(int32(count));
    memcpy(static_cast<void*>(out.GetData()), m.section<uint8_t>(SEC_MESH_DATA) + r.offset[stream], count * sizeof(T));
}

bool decode_mesh(const Model& m, const MeshConstantArgs& args, Mesh& out)
{
    const MeshRec& r = m.section<MeshRec>(SEC_MESHES)[args.mesh];
    const uint64_t v = r.vertex_count;
    copy_stream(out.positions, m, r, STREAM_POSITIONS, v);
    copy_stream(out.normals, m, r, STREAM_NORMALS, v);
    copy_stream(out.tangents, m, r, STREAM_TANGENTS, v);
    copy_stream(out.colors, m, r, STREAM_COLORS, v);
    for (uint32_t i = 0; i < AGES_CUSTOM_MAX_UVS; ++i) copy_stream(out.uvs[i], m, r, STREAM_UV0 + i, v);
    out.influences = r.influences;
    copy_stream(out.bone_indices, m, r, STREAM_BONE_INDICES, v * r.influences);
    copy_stream(out.bone_weights, m, r, STREAM_BONE_WEIGHTS, v * r.influences);
    copy_stream(out.indices, m, r, STREAM_INDICES, r.index_count);
    copy_stream(out.vertex_ids, m, r, STREAM_VERTEX_IDS, v);
    copy_stream(out.block_ids, m, r, STREAM_BLOCK_IDS, v);

    if (args.skeleton != NO_INDEX) {
        const SkeletonRec& s = m.section<SkeletonRec>(SEC_SKELETONS)[args.skeleton];
        const ages_custom_bone* bones = m.section<ages_custom_bone>(SEC_BONES) + s.first_bone;
        for (uint32_t i = 0; i < s.bone_count; ++i) out.bones.Add(bones[i]);
    }
    for (uint16 index : out.bone_indices)
        if (int32(index) >= out.bones.Num()) return false;

    const MorphRec* morphs = m.section<MorphRec>(SEC_MORPHS) + r.first_morph;
    const MorphDelta* deltas = m.section<MorphDelta>(SEC_MORPH_DATA);
    out.morphs.SetNum(int32(r.morph_count));
    for (uint32_t i = 0; i < r.morph_count; ++i) {
        out.morphs[int32(i)].name_id = morphs[i].name_id;
        for (uint32_t d = 0; d < morphs[i].delta_count; ++d)
            out.morphs[int32(i)].deltas.Add(deltas[morphs[i].first_delta + d]);
    }
    return true;
}

bool decode_image(const Model& m, uint32_t index, Image& out)
{
    const ImageRec& r = m.section<ImageRec>(SEC_IMAGES)[index];
    if (!image_init(out, r.width, r.height, r.mips, r.format) || uint64_t(out.data.Num()) != r.data_size) return false;
    memcpy(out.data.GetData(), m.section<uint8_t>(SEC_IMAGE_DATA) + r.data_offset, r.data_size);
    return true;
}

void decode_layout(const Model& m, uint32_t index, Layout& out)
{
    const LayoutRec& r = m.section<LayoutRec>(SEC_LAYOUTS)[index];
    out.grid_x = uint16_t(r.grid[0]);
    out.grid_y = uint16_t(r.grid[1]);
    out.strategy = r.strategy;
    out.reduction = r.reduction;
    out.max_x = uint16_t(r.max_grid[0]);
    out.max_y = uint16_t(r.max_grid[1]);
    const BlockRec* b = m.section<BlockRec>(SEC_BLOCKS) + r.first_block;
    for (uint32_t i = 0; i < r.block_count; ++i) {
        Block block;
        block.id = uint64_t(b[i].id_lo) | (uint64_t(b[i].id_hi) << 32);
        block.min_x = b[i].min[0];
        block.min_y = b[i].min[1];
        block.size_x = b[i].size[0];
        block.size_y = b[i].size[1];
        block.priority = b[i].priority;
        block.flags = b[i].flags;
        out.blocks.Add(block);
    }
}

uint64_t image_hash(const Image& im)
{
    uint64_t h = 14695981039346656037ull;
    auto mix = [&h](uint8_t b) { h ^= b; h *= 1099511628211ull; };
    mix(uint8_t(im.width)); mix(uint8_t(im.width >> 8));
    mix(uint8_t(im.height)); mix(uint8_t(im.height >> 8));
    mix(im.mips); mix(im.format);
    for (uint8 b : im.data) mix(b);
    return h;
}

} // namespace

/* ---- boxes ------------------------------------------------------------------------- */
template <class T>
Box<T>* Vm::new_box()
{
    return ::new (ages::portcore::mem_alloc(sizeof(Box<T>), alignof(Box<T>))) Box<T>();
}

template <class T>
void Vm::unref(Box<T>*& box)
{
    if (box && --box->refs == 0) {
        memory_ -= box->bytes;
        box->~Box<T>();
        ages::portcore::mem_free(box);
    }
    box = nullptr;
}

void Vm::drop(Value& v)
{
    unref(v.image);
    unref(v.layout);
    unref(v.mesh);
}

/* ---- control -------------------------------------------------------------------------- */
void Vm::start(const ages_host_api* host, const Model* model, const ages_custom_value* values,
               const VmOptions& options)
{
    release();
    host_ = host;
    model_ = model;
    options_ = options;
    context_.host = host;
    context_.parallel = options.parallel;
    status_ = AGES_CUSTOM_PENDING;
    ops_done_ = ops_scheduled_ = 0;
    for (uint32_t i = 0; i < model->param_count(); ++i) values_.Add(values[i]);

    const uint32_t ops = model->op_count();
    slots_.SetNum(int32(ops));
    slots_[0].done = true;
    auto use = [this](Address a) { if (a) ++slots_[int32(a)].users; };
    for (Address at = 1; at < ops; ++at) {
        for_each_input(*model, at, 0, 0, use);
        const OpType t = OpType(model->op_header(at).type);
        if (t == OpType::Conditional) {
            const auto a = model->args<ConditionalArgs>(at);
            use(a.yes);
            use(a.no);
        } else if (t == OpType::Switch) {
            const auto a = model->args<SwitchArgs>(at);
            use(a.def);
            for (uint32_t i = 0; i < a.case_count; ++i) {
                SwitchCase c;
                memcpy(&c, model->tail<SwitchArgs>(at) + i * sizeof c, sizeof c);
                use(c.at);
            }
        }
    }
    schedule(model->header->root);
}

void Vm::release()
{
    for (Slot& s : slots_) drop(s.value);
    slots_.Empty();
    stack_.Empty();
    values_.Empty();
    results_.components.Empty();
    results_.images.Empty();
    memory_ = 0;
}

void Vm::schedule(Address at)
{
    if (!slots_[int32(at)].done) {
        stack_.Add(Task{at, 0});
        ++ops_scheduled_;
    }
}

void Vm::finish(Address at, const Value& v)
{
    Slot& s = slots_[int32(at)];
    s.value = v;
    s.done = true;
    ++ops_done_;
}

void Vm::consume(Address at)
{
    if (!at) return;
    Slot& s = slots_[int32(at)];
    if (s.users && --s.users == 0) drop(s.value);
}

const Value& Vm::get(Address at) const { return slots_[int32(at)].value; }

ages_result Vm::step(uint64_t budget_ns, const int32_t* cancel)
{
    if (status_ != AGES_CUSTOM_PENDING) return status_;
    const uint64_t begin = host_->time_ns(host_->user);
    while (stack_.Num()) {
        if (cancel && __atomic_load_n(cancel, __ATOMIC_RELAXED)) return status_ = AGES_CUSTOM_ERR_CANCELLED;
        const Task task = stack_.Pop();
        if (slots_[int32(task.at)].done) continue;
        const ages_result r = run_op(task);
        if (r != AGES_OK) return status_ = r;
        if (options_.memory_budget && memory_ > options_.memory_budget) return status_ = AGES_CUSTOM_ERR_BUDGET;
        if (budget_ns && stack_.Num() && host_->time_ns(host_->user) - begin >= budget_ns) return AGES_CUSTOM_PENDING;
    }
    status_ = assemble();
    for (Slot& s : slots_) drop(s.value);
    return status_;
}

/* ---- one op ------------------------------------------------------------------------------ */
ages_result Vm::run_op(const Task& task)
{
    const Model& m = *model_;
    const Address at = task.at;
    const OpType type = OpType(m.op_header(at).type);

    if (type == OpType::Conditional || type == OpType::Switch) {
        if (task.stage == 0) {
            stack_.Add(Task{at, 1});
            for_each_input(m, at, 0, 0, [this](Address a) { schedule(a); });
            return AGES_OK;
        }
        Address selector, chosen;
        if (type == OpType::Conditional) {
            const auto a = m.args<ConditionalArgs>(at);
            selector = a.condition;
            chosen = get(selector).i ? a.yes : a.no;
        } else {
            const auto a = m.args<SwitchArgs>(at);
            selector = a.variable;
            chosen = selector ? a.def : 0; /* no variable: absent result */
            for (uint32_t i = 0; selector && i < a.case_count; ++i) {
                SwitchCase c;
                memcpy(&c, m.tail<SwitchArgs>(at) + i * sizeof c, sizeof c);
                if (c.at && c.condition == get(selector).i) { /* cases without a target are skipped */
                    chosen = c.at;
                    break;
                }
            }
        }
        if (task.stage == 1) {
            stack_.Add(Task{at, 2});
            schedule(chosen);
            return AGES_OK;
        }
        Value v = get(chosen);
        share(v.image);
        share(v.layout);
        share(v.mesh);
        consume(chosen);
        consume(selector);
        finish(at, v);
        return AGES_OK;
    }

    if (task.stage == 0) {
        bool waits = false;
        for_each_input(m, at, options_.lod_first, options_.lod_count, [&](Address a) {
            if (!slots_[int32(a)].done) waits = true;
        });
        if (waits) {
            stack_.Add(Task{at, 1});
            for_each_input(m, at, options_.lod_first, options_.lod_count, [this](Address a) { schedule(a); });
            return AGES_OK;
        }
    }

    Value v;
    bool ok = true;
    bool assembly = false;

    /* Runs `kernel` into a new box. A kernel failure fails the build. */
    auto image = [&](auto&& kernel) {
        v.image = new_box<Image>();
        ok = kernel(v.image->value);
        account(v.image->bytes, uint64_t(v.image->value.data.Num()));
    };
    auto mesh = [&](auto&& kernel) {
        v.mesh = new_box<Mesh>();
        ok = kernel(v.mesh->value);
        account(v.mesh->bytes, mesh_bytes(v.mesh->value));
    };
    auto layout = [&](auto&& kernel) {
        v.layout = new_box<Layout>();
        ok = kernel(v.layout->value);
        account(v.layout->bytes, uint64_t(v.layout->value.blocks.Num()) * sizeof(Block));
    };
    auto image_of = [this](Address a) -> const Image* { return get(a).image ? &get(a).image->value : nullptr; };
    auto mesh_of = [this](Address a) -> const Mesh* { return get(a).mesh ? &get(a).mesh->value : nullptr; };
    auto layout_of = [this](Address a) -> const Layout* { return get(a).layout ? &get(a).layout->value : nullptr; };
    auto pass_image = [&](Address a) { v.image = share(get(a).image); };
    auto pass_mesh = [&](Address a) { v.mesh = share(get(a).mesh); };

    /* An absent main input gives an absent result: the case does nothing. */
    switch (type) {
    case OpType::None: break;
    case OpType::BoolConstant:
    case OpType::IntConstant: v.i = int32_t(m.args<ConstantArgs>(at).value); break;
    case OpType::BoolParameter:
    case OpType::IntParameter: v.i = values_[int32(m.args<ParameterArgs>(at).param)].i; break;
    case OpType::ScalarParameter: v.color[0] = values_[int32(m.args<ParameterArgs>(at).param)].f[0]; break;
    case OpType::ColorParameter: memcpy(v.color, values_[int32(m.args<ParameterArgs>(at).param)].f, 16); break;
    case OpType::BoolEqualIntConst: {
        const auto a = m.args<EqualConstArgs>(at);
        v.i = get(a.value).i == a.constant;
        break;
    }
    case OpType::BoolAnd: { const auto a = m.args<BinaryArgs>(at); v.i = get(a.a).i && get(a.b).i; break; }
    case OpType::BoolOr: { const auto a = m.args<BinaryArgs>(at); v.i = get(a.a).i || get(a.b).i; break; }
    case OpType::BoolNot: v.i = !get(m.args<UnaryArgs>(at).a).i; break;
    case OpType::ScalarConstant: v.color[0] = m.args<ScalarConstantArgs>(at).value; break;
    case OpType::ScalarArithmetic: {
        const auto a = m.args<ArithmeticArgs>(at);
        v.color[0] = arithmetic(get(a.a).color[0], get(a.b).color[0], a.operation);
        break;
    }
    case OpType::ColorConstant: memcpy(v.color, m.args<ColorConstantArgs>(at).value, 16); break;
    case OpType::ColorArithmetic: {
        const auto a = m.args<ArithmeticArgs>(at);
        for (int i = 0; i < 4; ++i) v.color[i] = arithmetic(get(a.a).color[i], get(a.b).color[i], a.operation);
        break;
    }
    case OpType::ColorSwizzle: {
        const auto a = m.args<ColorSwizzleArgs>(at);
        for (int i = 0; i < 4; ++i) v.color[i] = get(a.source[i]).color[a.channel[i]];
        break;
    }
    case OpType::ColorFromScalars: {
        const auto a = m.args<ColorFromScalarsArgs>(at);
        for (int i = 0; i < 4; ++i) v.color[i] = a.v[i] ? get(a.v[i]).color[0] : (i == 3 ? 1.0f : 0.0f);
        break;
    }
    case OpType::ColorLinearToSrgb: {
        const Value& a = get(m.args<UnaryArgs>(at).a);
        for (int i = 0; i < 3; ++i) v.color[i] = linear_to_srgb(a.color[i]);
        v.color[3] = a.color[3];
        break;
    }
    case OpType::ColorSampleImage: {
        const auto a = m.args<ColorSampleImageArgs>(at);
        if (const Image* im = image_of(a.image)) {
            FVector4f c(0, 0, 0, 0);
            const float x = a.x ? get(a.x).color[0] : 0.5f, y = a.y ? get(a.y).color[0] : 0.5f;
            ok = image_sample(*im, x, y, a.filter, c);
            v.color[0] = c.X; v.color[1] = c.Y; v.color[2] = c.Z; v.color[3] = c.W;
        }
        break;
    }

    /* ---- images ---- */
    case OpType::ImageConstant:
        image([&](Image& out) { return decode_image(m, m.args<ConstantArgs>(at).value, out); });
        break;
    case OpType::ImageLayer: {
        const auto a = m.args<ImageLayerArgs>(at);
        const Image* base = image_of(a.base);
        const Image* blended = image_of(a.blended);
        if (base && blended)
            image([&](Image& out) {
                return op_image_layer(context_, out, *base, *blended, image_of(a.mask), a.blend, a.blend_alpha,
                                      a.alpha_source_channel, a.flags);
            });
        else pass_image(a.base);
        break;
    }
    case OpType::ImageLayerColor: {
        const auto a = m.args<ImageLayerArgs>(at);
        if (const Image* base = image_of(a.base)) {
            const float* c = get(a.blended).color;
            image([&](Image& out) {
                return op_image_layer_color(context_, out, *base, FVector4f(c[0], c[1], c[2], c[3]), image_of(a.mask),
                                            a.blend, a.blend_alpha, a.alpha_source_channel, a.flags);
            });
        }
        break;
    }
    case OpType::ImagePixelFormat: {
        const auto a = m.args<ImagePixelFormatArgs>(at);
        if (const Image* src = image_of(a.source)) {
            uint8_t format = a.format;
            /* format_if_alpha goes by the source format's channel count, not its pixels. */
            if (a.format_if_alpha && image_channels(src->format) > 3) format = a.format_if_alpha;
            if (!format || format == src->format) pass_image(a.source);
            else image([&](Image& out) { return op_image_pixel_format(context_, out, *src, format); });
        }
        break;
    }
    case OpType::ImageMipmap: {
        const auto a = m.args<ImageMipmapArgs>(at);
        if (const Image* src = image_of(a.source))
            image([&](Image& out) { return op_image_mipmap(context_, out, *src, a.levels, a.filter, a.address_mode); });
        break;
    }
    case OpType::ImageResize:
    case OpType::ImageResizeLike:
    case OpType::ImageResizeRel: {
        Address source = 0;
        uint32_t width = 0, height = 0;
        if (type == OpType::ImageResize) {
            const auto a = m.args<ImageResizeArgs>(at);
            source = a.source; width = a.size[0]; height = a.size[1];
        } else if (type == OpType::ImageResizeLike) {
            const auto a = m.args<BinaryArgs>(at);
            source = a.a;
            if (const Image* like = image_of(a.b)) { width = like->width; height = like->height; }
        } else {
            const auto a = m.args<ImageResizeRelArgs>(at);
            source = a.source;
            if (const Image* src = image_of(a.source)) {
                width = scaled_size(src->width, a.factor[0]);
                height = scaled_size(src->height, a.factor[1]);
            }
        }
        const Image* src = image_of(source);
        if (!src || !width || !height || (width == src->width && height == src->height)) pass_image(source);
        else image([&](Image& out) { return op_image_resize(context_, out, *src, uint16_t(width), uint16_t(height)); });
        break;
    }
    case OpType::ImageBlankLayout: {
        const auto a = m.args<ImageBlankLayoutArgs>(at);
        if (const Layout* l = layout_of(a.layout)) {
            const uint32_t width = uint32_t(l->grid_x) * a.block_size[0];
            const uint32_t height = uint32_t(l->grid_y) * a.block_size[1];
            image([&](Image& out) {
                uint32_t mips = a.generate_mipmaps ? a.mipmap_count : 1;
                if (!mips) { /* full chain */
                    mips = 1;
                    for (uint32_t s = width > height ? width : height; s > 1; s = (s + 1) / 2) ++mips; /* mip sizes round up */
                }
                if (!image_init(out, width, height, mips, a.format)) return false;
                memset(out.data.GetData(), 0, size_t(out.data.Num()));
                return true;
            });
        }
        break;
    }
    case OpType::ImageCompose: {
        const auto a = m.args<ImageComposeArgs>(at);
        const Image* base = image_of(a.base);
        const Image* block = image_of(a.block_image);
        const Layout* l = layout_of(a.layout);
        if (base && block && l)
            image([&](Image& out) {
                return op_image_compose(context_, out, *base, *block, image_of(a.mask), *l,
                                        uint64_t(a.block_id_lo) | (uint64_t(a.block_id_hi) << 32));
            });
        else pass_image(a.base);
        break;
    }
    case OpType::ImageMultiCompose: {
        const auto a = m.args<ImageMultiComposeArgs>(at);
        const Image* base = image_of(a.base);
        const Image* src = image_of(a.source);
        const Layout* l = layout_of(a.layout);
        const Layout* sl = layout_of(a.source_layout);
        if (base && src && l && sl)
            image([&](Image& out) { return op_image_multi_compose(context_, out, *base, *src, *l, *sl, a); });
        else pass_image(a.base);
        break;
    }
    case OpType::ImageInterpolate: {
        const auto a = m.args<ImageInterpolateArgs>(at);
        const Image* targets[MAX_INTERPOLATE];
        uint32_t count = 0;
        while (count < MAX_INTERPOLATE && image_of(a.targets[count])) {
            targets[count] = image_of(a.targets[count]);
            ++count;
        }
        if (count == 1) pass_image(a.targets[0]);
        else if (count)
            image([&](Image& out) {
                return op_image_interpolate(context_, out, targets, count, clamp01(get(a.factor).color[0]));
            });
        break;
    }
    case OpType::ImageSaturate:
    case OpType::ImageBinarise: {
        const auto a = m.args<BinaryArgs>(at);
        if (const Image* src = image_of(a.a))
            image([&](Image& out) {
                return type == OpType::ImageSaturate ? op_image_saturate(context_, out, *src, get(a.b).color[0])
                                                     : op_image_binarise(context_, out, *src, get(a.b).color[0]);
            });
        break;
    }
    case OpType::ImageLuminance:
    case OpType::ImageInvert: {
        if (const Image* src = image_of(m.args<UnaryArgs>(at).a))
            image([&](Image& out) {
                return type == OpType::ImageLuminance ? op_image_luminance(context_, out, *src)
                                                      : op_image_invert(context_, out, *src);
            });
        break;
    }
    case OpType::ImageSwizzle: {
        const auto a = m.args<ImageSwizzleArgs>(at);
        const Image* sources[4];
        for (int i = 0; i < 4; ++i) sources[i] = image_of(a.source[i]);
        int first = 0; /* the first connected source decides the size; without it there is no result */
        while (first < 3 && !a.source[first]) ++first;
        if (sources[first])
            image([&](Image& out) { return op_image_swizzle(context_, out, a.format, sources, a.channel); });
        break;
    }
    case OpType::ImageColorMap: {
        const auto a = m.args<ImageColorMapArgs>(at);
        const Image* base = image_of(a.base);
        const Image* mask = image_of(a.mask);
        const Image* map = image_of(a.map);
        if (base && mask && map)
            image([&](Image& out) { return op_image_color_map(context_, out, *base, *mask, *map); });
        else pass_image(a.base);
        break;
    }
    case OpType::ImagePlainColor: {
        const auto a = m.args<ImagePlainColorArgs>(at);
        const float* c = get(a.color).color;
        uint8_t lods = a.lods;
        if (!lods) /* 0: ceil(log2(longest side)), at least 1 */
            while ((1u << lods) < uint32_t(a.size[0] > a.size[1] ? a.size[0] : a.size[1])) ++lods;
        if (!lods) lods = 1;
        image([&](Image& out) {
            return op_image_plain_color(context_, out, FVector4f(c[0], c[1], c[2], c[3]), a.size[0], a.size[1],
                                        a.format, lods);
        });
        break;
    }
    case OpType::ImageCrop: {
        const auto a = m.args<ImageCropArgs>(at);
        if (const Image* src = image_of(a.source))
            image([&](Image& out) {
                return op_image_crop(context_, out, *src, a.min[0], a.min[1], a.size[0], a.size[1]);
            });
        break;
    }
    case OpType::ImagePatch: {
        const auto a = m.args<ImagePatchArgs>(at);
        const Image* base = image_of(a.base);
        const Image* patch = image_of(a.patch);
        if (base && patch)
            image([&](Image& out) { return op_image_patch(context_, out, *base, *patch, a.min[0], a.min[1]); });
        else pass_image(a.base);
        break;
    }

    /* ---- layouts ---- */
    case OpType::LayoutConstant:
        layout([&](Layout& out) { decode_layout(m, m.args<ConstantArgs>(at).value, out); return true; });
        break;
    case OpType::LayoutPack:
        if (const Layout* l = layout_of(m.args<UnaryArgs>(at).a))
            layout([&](Layout& out) { return op_layout_pack(context_, out, *l); });
        break;
    case OpType::LayoutMerge: {
        const auto a = m.args<BinaryArgs>(at);
        const Layout* x = layout_of(a.a);
        const Layout* y = layout_of(a.b);
        if (x && y) layout([&](Layout& out) { return op_layout_merge(context_, out, *x, *y); });
        else v.layout = share(get(x ? a.a : a.b).layout);
        break;
    }
    case OpType::LayoutRemoveBlocks: {
        const auto a = m.args<BinaryArgs>(at);
        const Layout* l = layout_of(a.a);
        const Mesh* used_by = mesh_of(a.b);
        if (l && used_by) layout([&](Layout& out) { return op_layout_remove_blocks(context_, out, *l, *used_by); });
        else v.layout = share(get(a.a).layout);
        break;
    }

    /* ---- meshes ---- */
    case OpType::MeshConstant:
        mesh([&](Mesh& out) { return decode_mesh(m, m.args<MeshConstantArgs>(at), out); });
        break;
    case OpType::MeshApplyLayout: {
        const auto a = m.args<MeshApplyLayoutArgs>(at);
        const Mesh* src = mesh_of(a.mesh);
        const Layout* l = layout_of(a.layout);
        if (src && l) mesh([&](Mesh& out) { return op_mesh_apply_layout(context_, out, *src, *l, a.channel); });
        else pass_mesh(a.mesh);
        break;
    }
    case OpType::MeshPrepareLayout: {
        const auto a = m.args<MeshPrepareLayoutArgs>(at);
        const Mesh* src = mesh_of(a.mesh);
        const Layout* l = layout_of(a.layout);
        if (src && l) mesh([&](Mesh& out) { return op_mesh_prepare_layout(context_, out, *src, *l, a); });
        else pass_mesh(a.mesh);
        break;
    }
    case OpType::MeshDifference: {
        const auto a = m.args<BinaryArgs>(at);
        const Mesh* x = mesh_of(a.a);
        const Mesh* y = mesh_of(a.b);
        if (x && y) mesh([&](Mesh& out) { return op_mesh_difference(context_, out, *x, *y); });
        break;
    }
    case OpType::MeshMorph: {
        const auto a = m.args<MeshMorphArgs>(at);
        const float factor = get(a.factor).color[0];
        const Mesh* base = mesh_of(a.base);
        if (base && fabsf(factor) > 1e-8f) /* false for NaN too */
            mesh([&](Mesh& out) { return op_mesh_morph(context_, out, *base, a.name_id, factor); });
        else pass_mesh(a.base);
        break;
    }
    case OpType::MeshMerge: {
        const auto a = m.args<MeshMergeArgs>(at);
        const Mesh* x = mesh_of(a.base);
        const Mesh* y = mesh_of(a.added);
        /* A side with no vertices is ignored. */
        if (x && y && x->vertex_count() && y->vertex_count())
            mesh([&](Mesh& out) { return op_mesh_merge(context_, out, *x, *y); });
        else pass_mesh(x && (x->vertex_count() || !y) ? a.base : a.added);
        break;
    }
    case OpType::MeshMaskClipMesh:
    case OpType::MeshMaskDiff: {
        const auto a = m.args<BinaryArgs>(at);
        const Mesh* x = mesh_of(a.a);
        const Mesh* y = mesh_of(a.b);
        if (x && y)
            mesh([&](Mesh& out) {
                return type == OpType::MeshMaskDiff ? op_mesh_mask_diff(context_, out, *x, *y)
                                                    : op_mesh_mask_clip_mesh(context_, out, *x, *y);
            });
        break;
    }
    case OpType::MeshRemoveMask: {
        const auto a = m.args<MeshRemoveMaskArgs>(at);
        const Mesh* src = mesh_of(a.source);
        const Mesh* mask = mesh_of(a.mask);
        if (src && mask) mesh([&](Mesh& out) { return op_mesh_remove_mask(context_, out, *src, *mask, a.cull); });
        else pass_mesh(a.source);
        break;
    }
    case OpType::MeshFormat: {
        const auto a = m.args<MeshFormatArgs>(at);
        const Mesh* src = mesh_of(a.source);
        const Mesh* format = mesh_of(a.format);
        if (src && format) mesh([&](Mesh& out) { return op_mesh_format(context_, out, *src, *format, a.flags); });
        else pass_mesh(a.source);
        break;
    }
    case OpType::MeshExtractLayoutBlock: {
        const auto a = m.args<MeshExtractBlockArgs>(at);
        if (const Mesh* src = mesh_of(a.mesh)) {
            TArray<uint64> ids;
            const uint8_t* p = m.tail<MeshExtractBlockArgs>(at);
            for (uint32_t i = 0; i < a.block_count; ++i)
                ids.Add(uint64(word_at(p, 2 * i)) | (uint64(word_at(p, 2 * i + 1)) << 32));
            mesh([&](Mesh& out) {
                return op_mesh_extract_blocks(context_, out, *src, a.channel, reinterpret_cast<const uint64_t*>(ids.GetData()),
                                              a.block_count);
            });
        }
        break;
    }
    case OpType::MeshTransform: {
        const auto a = m.args<MeshTransformArgs>(at);
        if (const Mesh* src = mesh_of(a.source))
            mesh([&](Mesh& out) { return op_mesh_transform(context_, out, *src, a.matrix); });
        break;
    }
    case OpType::MeshClipWithMesh: {
        const auto a = m.args<MeshClipArgs>(at);
        const Mesh* src = mesh_of(a.source);
        const Mesh* clip = mesh_of(a.clip);
        if (src && clip) mesh([&](Mesh& out) { return op_mesh_clip_with_mesh(context_, out, *src, *clip, a.cull); });
        else pass_mesh(a.source);
        break;
    }

    /* Assembly ops produce nothing here: assemble() reads their inputs. */
    case OpType::SurfaceNew:
    case OpType::LodNew:
    case OpType::ComponentNew:
    case OpType::ObjectNew: assembly = true; break;

    default: return AGES_CUSTOM_ERR_UNSUPPORTED_OP;
    }

    if (!ok) {
        drop(v);
        host_->log(host_->user, AGES_LOG_ERROR, "custom", "build: an operation failed on its inputs");
        return AGES_ERR_CORRUPT_DATA;
    }
    if (!assembly) for_each_input(m, at, options_.lod_first, options_.lod_count, [this](Address a) { consume(a); });
    finish(at, v);
    return AGES_OK;
}

/* ---- assembly ------------------------------------------------------------------------------ */
uint32_t Vm::add_image(const Box<Image>* box)
{
    const Image& src = box->value;
    uint32_t skip = options_.mips_to_skip;
    if (skip + 1u > src.mips) skip = src.mips ? src.mips - 1u : 0u;
    uint64_t offset = 0;
    for (uint32_t mip = 0; mip < skip; ++mip) offset += image_mip_bytes(src.width, src.height, src.format, mip);

    ResultImage r;
    r.image.width = uint16_t((uint32_t(src.width) + (1u << skip) - 1u) >> skip); /* mip sizes round up */
    r.image.height = uint16_t((uint32_t(src.height) + (1u << skip) - 1u) >> skip);
    r.image.mips = uint8_t(src.mips - skip);
    r.image.format = src.format;
    r.image.data.Append(src.data.GetData() + offset, int32(uint64_t(src.data.Num()) - offset));
    r.content_hash = image_hash(r.image);

    for (int32 i = 0; i < results_.images.Num(); ++i) {
        const ResultImage& o = results_.images[i];
        if (o.content_hash == r.content_hash && o.image.data == r.image.data && o.image.width == r.image.width &&
            o.image.format == r.image.format)
            return uint32_t(i);
    }
    memory_ += uint64_t(r.image.data.Num());
    results_.images.Add(static_cast<ResultImage&&>(r));
    return uint32_t(results_.images.Num() - 1);
}

ages_result Vm::assemble_lod(Address lod, ResultLod& out)
{
    const Model& m = *model_;
    const auto list = m.args<ListArgs>(lod);
    const uint8_t* refs = m.tail<ListArgs>(lod);
    for (uint32_t s = 0; s < list.count; ++s) {
        const Address at = word_at(refs, s);
        const auto a = m.args<SurfaceNewArgs>(at);
        if (!get(a.mesh).mesh) continue; /* switched off */
        const Mesh& added = get(a.mesh).mesh->value;

        ResultSurface surface;
        surface.name_id = a.name_id;
        surface.material_ref = uint64_t(a.material_lo) | (uint64_t(a.material_hi) << 32);
        surface.first_index = uint32_t(out.mesh.indices.Num());
        surface.index_count = uint32_t(added.indices.Num());
        if (out.surfaces.Num() == 0) {
            out.mesh = added;
        } else {
            Mesh merged;
            if (!op_mesh_merge(context_, merged, out.mesh, added)) return AGES_ERR_CORRUPT_DATA;
            out.mesh = static_cast<Mesh&&>(merged);
        }
        const uint8_t* p = m.tail<SurfaceNewArgs>(at);
        for (uint32_t i = 0; i < a.value_count; ++i) {
            SurfaceValueRef ref;
            memcpy(&ref, p + i * sizeof ref, sizeof ref);
            ages_custom_surface_value value = {};
            value.name_id = ref.name_id;
            value.type = ref.type;
            if (ref.type == AGES_CUSTOM_VALUE_IMAGE) {
                if (!get(ref.at).image) continue;
                value.image_index = add_image(get(ref.at).image);
            } else {
                memcpy(value.f, get(ref.at).color, sizeof value.f);
            }
            surface.values.Add(value);
        }
        out.surfaces.Add(static_cast<ResultSurface&&>(surface));
    }
    out.mesh.morphs.Empty();
    out.mesh.surfaces.Empty();
    memory_ += mesh_bytes(out.mesh);
    return AGES_OK;
}

ages_result Vm::assemble()
{
    const Model& m = *model_;
    const Address root = m.header->root;
    const auto components = m.args<ListArgs>(root);
    for (uint32_t c = 0; c < components.count; ++c) {
        const Address at = word_at(m.tail<ListArgs>(root), c);
        const auto lods = m.args<ListArgs>(at);
        const uint32_t end = options_.lod_count && options_.lod_first + options_.lod_count < lods.count
                                 ? options_.lod_first + options_.lod_count
                                 : lods.count;
        ResultComponent component;
        component.name_id = lods.name_id;
        for (uint32_t l = options_.lod_first; l < end; ++l) {
            ResultLod lod;
            const ages_result r = assemble_lod(word_at(m.tail<ListArgs>(at), l), lod);
            if (r != AGES_OK) return r;

            /* One skeleton per component: unite the LODs' bones by name and remap. */
            TArray<uint16> remap;
            for (const ages_custom_bone& bone : lod.mesh.bones) {
                int32 found = 0;
                while (found < component.bones.Num() && component.bones[found].name_id != bone.name_id) ++found;
                if (found == component.bones.Num()) {
                    ages_custom_bone copy = bone;
                    copy.parent = bone.parent >= 0 ? int32(remap[bone.parent]) : -1;
                    component.bones.Add(copy);
                }
                remap.Add(uint16(found));
            }
            for (uint16& index : lod.mesh.bone_indices) index = remap[int32(index)];
            lod.mesh.bones.Empty();
            component.lods.Add(static_cast<ResultLod&&>(lod));
        }
        results_.components.Add(static_cast<ResultComponent&&>(component));
    }
    if (options_.memory_budget && memory_ > options_.memory_budget) return AGES_CUSTOM_ERR_BUDGET;
    return AGES_OK;
}

} // namespace custom
} // namespace ages

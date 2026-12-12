// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The planner and the resource pool (DESIGN section 6, tracks/COMMON.md).
//
// plan_begin works on a copy of the pool and swaps it in only on success, so a
// failed plan changes nothing. In order: resolve every reachable node (size,
// format, values, content hash), decide which must run, pin the cached results
// that will be read, then allocate resources and emit passes in topological
// order.
#include "tg_internal.hpp"

namespace ages {
namespace tg {

uint32_t format_bytes(int32_t format)
{
    switch (format) {
    case AGES_TG_FORMAT_R8: return 1;
    case AGES_TG_FORMAT_RG8:
    case AGES_TG_FORMAT_R16F: return 2;
    case AGES_TG_FORMAT_RGBA8:
    case AGES_TG_FORMAT_RG16F:
    case AGES_TG_FORMAT_R32F: return 4;
    case AGES_TG_FORMAT_RGBA16F: return 8;
    default: return 16;
    }
}

uint32_t format_channels(int32_t format)
{
    switch (format) {
    case AGES_TG_FORMAT_R8:
    case AGES_TG_FORMAT_R16F:
    case AGES_TG_FORMAT_R32F: return 1;
    case AGES_TG_FORMAT_RG8:
    case AGES_TG_FORMAT_RG16F: return 2;
    default: return 4;
    }
}

uint64_t resource_bytes(uint32_t width, uint32_t height, int32_t format)
{
    return uint64_t(width) * height * format_bytes(format);
}

namespace {

constexpr uint32_t kNone = AGES_TG_NONE;

uint64_t mix(uint64_t h, const void* data, uint64_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (uint64_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}
template <class T>
uint64_t mix_value(uint64_t h, const T& v)
{
    return mix(h, &v, sizeof(v));
}
constexpr uint64_t kHashStart = 14695981039346656037ull;
uint64_t nonzero(uint64_t h) { return h ? h : 1; }

uint32_t scramble(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

int32_t clamp_log2(int32_t v)
{
    return v < AGES_TG_MIN_SIZE_LOG2 ? AGES_TG_MIN_SIZE_LOG2
                                     : (v > AGES_TG_MAX_SIZE_LOG2 ? AGES_TG_MAX_SIZE_LOG2 : v);
}
int32_t ceil_log2(uint32_t v)
{
    int32_t l = 0;
    while (l < 31 && (1u << l) < v) ++l;
    return l;
}
void limit_size(int32_t max_log2, int32_t* lw, int32_t* lh)
{
    const int32_t larger = *lw > *lh ? *lw : *lh;
    if (max_log2 <= 0 || larger <= max_log2) return;
    *lw = clamp_log2(*lw - (larger - max_log2));
    *lh = clamp_log2(*lh - (larger - max_log2));
}

int32_t precision_of(int32_t format)
{
    switch (format) {
    case AGES_TG_FORMAT_R8:
    case AGES_TG_FORMAT_RG8:
    case AGES_TG_FORMAT_RGBA8: return 8;
    case AGES_TG_FORMAT_R32F:
    case AGES_TG_FORMAT_RGBA32F: return 32;
    default: return 16;
    }
}
int32_t format_for(uint32_t channels, int32_t precision)
{
    if (channels == 1)
        return precision == 8 ? AGES_TG_FORMAT_R8 : (precision == 32 ? AGES_TG_FORMAT_R32F : AGES_TG_FORMAT_R16F);
    return precision == 8 ? AGES_TG_FORMAT_RGBA8
                          : (precision == 32 ? AGES_TG_FORMAT_RGBA32F : AGES_TG_FORMAT_RGBA16F);
}

struct Node {
    uint32_t op;
    uint32_t canon;      // first node with the same content; kNone = unreachable
    uint32_t reach;
    uint32_t need;
    uint32_t compute;
    uint32_t reads;      // consumers that run, plus graph outputs and previews
    uint32_t resource;
    int32_t log2_width, log2_height, format;
    uint32_t const_mask;
    uint32_t seed;
    uint32_t variant;
    uint32_t input_node[AGES_TG_MAX_OP_INPUTS];  // canonical source, or kNone
    uint32_t literal[AGES_TG_MAX_OP_INPUTS];     // ramp literal index, or kNone
    uint64_t hash;
    uint64_t lut_hash[AGES_TG_MAX_OP_INPUTS];    // 0 = not a ramp input
    uint64_t ref_id;     // image or host id
    uint64_t ref_version;
    float const_value[AGES_TG_MAX_OP_INPUTS][4];
    float param[AGES_TG_MAX_OP_PARAMS][4];
};

struct Builder {
    ages_plugin_ctx& ctx;
    const Graph& g;
    const Instance& inst;
    const ages_tg_plan_request& request;
    uint64_t serial;
    uint64_t used_bytes;
    uint64_t peak_bytes;
    Array<Resource> work;  // the pool being edited
    Array<Node> nodes;

    Builder(ages_plugin_ctx& c, const Graph& graph, const Instance& i, const ages_tg_plan_request& r)
        : ctx(c), g(graph), inst(i), request(r), serial(c.next_serial), used_bytes(0), peak_bytes(0),
          work(c.host, AGES_MEM_STATE), nodes(c.host, AGES_MEM_TEMP)
    {
    }

    // ---- pool -------------------------------------------------------------

    uint64_t content(const Resource& r) const { return r.last_use == serial ? r.plan_hash : r.hash; }

    // A resource already holding `hash`, or kNone.
    uint32_t find_content(uint64_t hash, uint32_t width, uint32_t height, int32_t format) const
    {
        const bool force = (request.flags & AGES_TG_PLAN_FORCE) != 0;
        for (uint32_t i = 0; i < work.size(); ++i) {
            const Resource& r = work[i];
            if (!r.alive || r.width != width || r.height != height || r.format != format) continue;
            if (r.last_use == serial ? r.plan_hash == hash : (!force && r.hash == hash)) return i;
        }
        return kNone;
    }

    // Mark an existing resource as read by this plan, keeping its content.
    void keep(uint32_t id, uint64_t hash, uint32_t reads)
    {
        Resource& r = work[id];
        r.last_use = serial;
        r.plan_hash = hash;
        r.pins += reads;
    }

    // Take over an unpinned resource for new content.
    uint32_t take(uint32_t id)
    {
        Resource& r = work[id];
        r.hash = 0;
        r.plan_hash = 0;
        r.last_use = serial;
        return id;
    }

    ages_result acquire(uint32_t width, uint32_t height, int32_t format, uint32_t* out_id)
    {
        for (uint32_t i = 0; i < work.size(); ++i) {
            const Resource& r = work[i];
            if (r.alive && !r.pins && r.width == width && r.height == height && r.format == format && !content(r)) {
                *out_id = take(i);
                return AGES_OK;
            }
        }
        const uint64_t bytes = resource_bytes(width, height, format);
        while (used_bytes + bytes > ctx.budget) {
            // Least recently used. A resource this plan already touched may be
            // overwritten (same descriptor) but never destroyed: resource ops
            // all run before the first pass.
            uint32_t victim = kNone;
            bool reuse = false;
            for (uint32_t i = 0; i < work.size(); ++i) {
                const Resource& r = work[i];
                if (!r.alive || r.pins) continue;
                const bool same = r.width == width && r.height == height && r.format == format;
                if (!same && r.last_use == serial) continue;
                if (victim == kNone || r.last_use < work[victim].last_use) {
                    victim = i;
                    reuse = same;
                }
            }
            if (victim == kNone) return AGES_TG_ERR_BUDGET;
            if (reuse) {
                *out_id = take(victim);
                return AGES_OK;
            }
            Resource& r = work[victim];
            const ages_tg_resource_op destroy = {AGES_TG_RESOURCE_DESTROY, victim, r.width, r.height, r.format, 0};
            if (!ctx.plan.ops.push(destroy)) return AGES_ERR_OUT_OF_MEMORY;
            used_bytes -= resource_bytes(r.width, r.height, r.format);
            r.alive = 0;
        }
        uint32_t id = 0;
        while (id < work.size() && work[id].alive) ++id;
        if (id == work.size() && !work.resize(id + 1)) return AGES_ERR_OUT_OF_MEMORY;
        work[id] = Resource{width, height, format, 0, 0, 0, serial, 1, 0};
        const ages_tg_resource_op create = {AGES_TG_RESOURCE_CREATE, id, width, height, format, 0};
        if (!ctx.plan.ops.push(create)) return AGES_ERR_OUT_OF_MEMORY;
        used_bytes += bytes;
        if (used_bytes > peak_bytes) peak_bytes = used_bytes;
        *out_id = id;
        return AGES_OK;
    }

    void release(uint32_t id)
    {
        if (work[id].pins) --work[id].pins;
    }

    // ---- data and passes -----------------------------------------------------

    ages_result add_data(const void* data, uint32_t size, uint32_t* out_offset)
    {
        Array<uint64_t>& d = ctx.plan.data;
        const uint32_t at = d.size();
        const uint32_t words = (size + 7u) / 8u;
        if (at > (1u << 27) || !d.resize(at + words)) return AGES_ERR_OUT_OF_MEMORY;
        memcpy(d.data() + at, data, size);
        *out_offset = at * 8u;
        return AGES_OK;
    }

    struct PassSpec {
        uint64_t node_uid;
        uint32_t kernel_id;
        int32_t kind;
        uint32_t output;
        uint32_t input_count;
        uint32_t inputs[AGES_TG_MAX_OP_INPUTS];
    };

    // One pass per tile for KERNEL and IMPORT; one pass for UPLOAD and HOST.
    // `constants` is filled in per tile for KERNEL and HOST passes.
    ages_result emit(const PassSpec& spec, ages_tg_constants* constants, const void* data, uint32_t data_size)
    {
        const uint32_t width = work[spec.output].width, height = work[spec.output].height;
        const bool tiled = spec.kind == AGES_TG_PASS_KERNEL || spec.kind == AGES_TG_PASS_IMPORT;
        const uint32_t tile = 1u << ctx.tile_log2;
        const uint32_t step_x = tiled && width > tile ? tile : width;
        const uint32_t step_y = tiled && height > tile ? tile : height;
        for (uint32_t y = 0; y < height; y += step_y) {
            for (uint32_t x = 0; x < width; x += step_x) {
                ages_tg_pass p;
                memset(static_cast<void*>(&p), 0, sizeof(p));
                p.node_uid = spec.node_uid;
                p.kernel_id = spec.kernel_id;
                p.kind = spec.kind;
                p.width = width;
                p.height = height;
                p.tile_x = x;
                p.tile_y = y;
                p.tile_width = width - x < step_x ? width - x : step_x;
                p.tile_height = height - y < step_y ? height - y : step_y;
                p.output = spec.output;
                p.input_count = spec.input_count;
                for (uint32_t k = 0; k < AGES_TG_MAX_OP_INPUTS; ++k)
                    p.inputs[k] = k < spec.input_count ? spec.inputs[k] : kNone;
                ages_result r = AGES_OK;
                if (constants) {
                    constants->size[0] = float(width);
                    constants->size[1] = float(height);
                    constants->size[2] = 1.0f / float(width);
                    constants->size[3] = 1.0f / float(height);
                    constants->tile[0] = x;
                    constants->tile[1] = y;
                    constants->tile[2] = p.tile_width;
                    constants->tile[3] = p.tile_height;
                }
                if (spec.kind == AGES_TG_PASS_KERNEL) {
                    p.data_size = sizeof(*constants);
                    r = add_data(constants, p.data_size, &p.data_offset);
                } else if (spec.kind == AGES_TG_PASS_HOST) {
                    ages_tg_host_data host_data;
                    memcpy(&host_data.host_id, data, sizeof(host_data.host_id));
                    host_data.constants = *constants;
                    p.data_size = sizeof(host_data);
                    r = add_data(&host_data, p.data_size, &p.data_offset);
                } else {
                    p.data_size = data_size;
                    r = add_data(data, data_size, &p.data_offset);
                }
                if (r != AGES_OK) return r;
                if (!ctx.plan.passes.push(p)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        return AGES_OK;
    }

    ages_result add_write(uint32_t resource, uint32_t first_pass, uint64_t hash)
    {
        const Write w = {resource, first_pass, ctx.plan.passes.size(), 0, hash};
        return ctx.plan.writes.push(w) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }

    // ---- phase 1: resolve -----------------------------------------------------

    const float* pin_value(const ages_tg_node_def& n, uint32_t pin, const PinDef& def, uint64_t* out_ref) const
    {
        *out_ref = 0;
        const ages_tg_binding_def* b = pin < n.binding_count ? &g.bindings[n.binding_begin + pin] : nullptr;
        if (b && b->kind == AGES_TG_BIND_LITERAL) {
            const ages_tg_literal_def& l = g.literals[b->a];
            if (l.type == AGES_TG_TYPE_IMAGE_REF || l.type == AGES_TG_TYPE_HOST_REF)
                memcpy(out_ref, g.data + l.data_offset, 8);
            return l.value;
        }
        if (b && b->kind == AGES_TG_BIND_PARAM) {
            *out_ref = inst.values[b->a].ref_id;
            return inst.values[b->a].value;
        }
        return def.def;
    }

    static int32_t value_type_of(const Graph& g, const ages_tg_binding_def* b, int32_t fallback)
    {
        if (b && b->kind == AGES_TG_BIND_LITERAL) return g.literals[b->a].type;
        if (b && b->kind == AGES_TG_BIND_PARAM) return g.params[b->a].type;
        return fallback;
    }

    ages_result resolve(uint32_t index)
    {
        const ages_tg_node_def& n = g.nodes[index];
        Node& node = nodes[index];
        const OpEntry& op = ctx.catalog.ops[node.op];
        const int32_t graph_lw = inst.log2_width ? inst.log2_width : g.header->default_log2_width;
        const int32_t graph_lh = inst.log2_height ? inst.log2_height : g.header->default_log2_height;

        node.seed = n.seed ? n.seed : uint32_t(n.uid ^ (n.uid >> 32));
        node.seed = scramble(inst.seed ^ (node.seed * 0x9E3779B9u));

        uint32_t first_source = kNone, widest = 0;
        bool coloured_constant = false;
        for (uint32_t k = 0; k < AGES_TG_MAX_OP_INPUTS; ++k) {
            node.input_node[k] = kNone;
            node.literal[k] = kNone;
        }
        for (uint32_t pin = 0; pin < ctx.catalog.pin_count(node.op); ++pin) {
            const PinDef& def = ctx.catalog.pin(node.op, pin);
            const ages_tg_binding_def* b = pin < n.binding_count ? &g.bindings[n.binding_begin + pin] : nullptr;
            uint64_t ref = 0;
            if (def.pin_class == AGES_TG_PIN_INPUT) {
                const uint32_t k = def.slot;
                if (def.type == AGES_TG_TYPE_GRADIENT || def.type == AGES_TG_TYPE_CURVE) {
                    uint64_t h = mix_value(mix(kHashStart, "lut", 3), def.type);
                    if (b && b->kind == AGES_TG_BIND_LITERAL) {
                        const ages_tg_literal_def& l = g.literals[b->a];
                        node.literal[k] = b->a;
                        h = mix(h, g.data + l.data_offset,
                                uint64_t(l.count) * (def.type == AGES_TG_TYPE_GRADIENT ? 20 : 16));
                    }
                    node.lut_hash[k] = nonzero(h);
                    continue;
                }
                if (b && b->kind == AGES_TG_BIND_EDGE) {
                    node.input_node[k] = nodes[b->a].canon;
                    const uint32_t channels = format_channels(nodes[node.input_node[k]].format);
                    if (first_source == kNone) first_source = node.input_node[k];
                    if (channels > widest) widest = channels;
                    continue;
                }
                const float* v = pin_value(n, pin, def, &ref);
                const int32_t type = value_type_of(g, b, AGES_TG_TYPE_FLOAT4);
                float* c = node.const_value[k];
                if (type == AGES_TG_TYPE_FLOAT || type == AGES_TG_TYPE_INT || type == AGES_TG_TYPE_BOOL) {
                    c[0] = c[1] = c[2] = v[0];
                    c[3] = 1;
                } else {
                    c[0] = v[0];
                    c[1] = v[1];
                    c[2] = type == AGES_TG_TYPE_FLOAT2 ? 0 : v[2];
                    c[3] = type == AGES_TG_TYPE_FLOAT2 || type == AGES_TG_TYPE_FLOAT3 ? 1 : v[3];
                }
                node.const_mask |= 1u << k;
                if (b && b->kind != AGES_TG_BIND_DEFAULT && (c[0] != c[1] || c[1] != c[2] || c[3] != 1))
                    coloured_constant = true;
                continue;
            }
            // Parameter pin.
            const float* v = pin_value(n, pin, def, &ref);
            float* p = node.param[def.slot];
            if (def.type == AGES_TG_TYPE_IMAGE_REF || def.type == AGES_TG_TYPE_HOST_REF) {
                node.ref_id = ref;
                continue;
            }
            for (uint32_t c = 0; c < 4; ++c) {
                p[c] = v[c];
                if (def.min_value < def.max_value)
                    p[c] = p[c] < def.min_value ? def.min_value : (p[c] > def.max_value ? def.max_value : p[c]);
            }
            if (def.type == AGES_TG_TYPE_INT || def.type == AGES_TG_TYPE_BOOL || def.type == AGES_TG_TYPE_ENUM) {
                const float f = p[0] > 1e9f ? 1e9f : (p[0] < -1e9f ? -1e9f : p[0]);
                p[0] = float(int32_t(f < 0 ? f - 0.5f : f + 0.5f));
                if (def.flags & AGES_TG_PIN_VARIANT) node.variant = uint32_t(int32_t(p[0]));
            }
        }

        // Size.
        int32_t lw = graph_lw, lh = graph_lh;
        const Image* image = nullptr;
        if (node.op == OP_image) {
            image = ctx.image(node.ref_id);
            if (image) node.ref_version = image->desc.content_version;
        }
        if (n.size_mode == AGES_TG_SIZE_ABSOLUTE) {
            lw = n.size_x;
            lh = n.size_y;
        } else if (n.size_mode == AGES_TG_SIZE_INPUT) {
            if (first_source != kNone) {
                lw = nodes[first_source].log2_width;
                lh = nodes[first_source].log2_height;
            } else if (image) {
                lw = ceil_log2(image->desc.width);
                lh = ceil_log2(image->desc.height);
            }
            lw += n.size_x;
            lh += n.size_y;
        }
        node.log2_width = clamp_log2(lw);
        node.log2_height = clamp_log2(lh);
        limit_size(request.max_log2, &node.log2_width, &node.log2_height);

        // Format.
        uint32_t channels = 1;
        if (node.op == OP_image) {
            channels = image ? format_channels(image->desc.format) : 4;
        } else if (op.channels_rule == AGES_TG_CHANNELS_COLOR) {
            channels = 4;
        } else if (op.channels_rule == AGES_TG_CHANNELS_SAME) {
            channels = first_source != kNone ? format_channels(nodes[first_source].format)
                                             : (coloured_constant ? 4 : 1);
        } else if (op.channels_rule == AGES_TG_CHANNELS_WIDEST) {
            channels = widest > 1 || coloured_constant ? 4 : 1;
        }
        node.format = n.format != AGES_TG_FORMAT_AUTO
                          ? n.format
                          : format_for(channels == 1 ? 1 : 4, precision_of(g.header->default_format));

        // Content hash: everything that can change a pixel, never an id.
        uint64_t h = mix_value(kHashStart, op.kind_id);
        h = mix_value(h, kOpVersion);
        h = mix_value(h, node.log2_width);
        h = mix_value(h, node.log2_height);
        h = mix_value(h, node.format);
        h = mix_value(h, node.const_mask);
        h = mix(h, node.param, sizeof(node.param));
        for (uint32_t k = 0; k < op.input_count; ++k) {
            if (node.input_node[k] != kNone) h = mix_value(h, nodes[node.input_node[k]].hash);
            else if (node.lut_hash[k]) h = mix_value(h, node.lut_hash[k]);
            else h = mix(h, node.const_value[k], sizeof(node.const_value[k]));
        }
        if (node.op == OP_noise || node.op == OP_host_material) h = mix_value(h, node.seed);
        h = mix_value(h, node.ref_id);
        h = mix_value(h, node.ref_version);
        node.hash = nonzero(h);
        return AGES_OK;
    }

    // ---- phase 3: emit ---------------------------------------------------------

    void bake_lut(const Node& node, uint32_t k, int32_t type, float* texels) const
    {
        const uint32_t w = AGES_TG_LUT_WIDTH;
        if (node.literal[k] == kNone) {  // default: black to white, or the identity curve
            for (uint32_t i = 0; i < w; ++i) {
                const float t = float(i) / float(w - 1);
                texels[i * 4 + 0] = texels[i * 4 + 1] = texels[i * 4 + 2] = t;
                texels[i * 4 + 3] = 1;
            }
            return;
        }
        const ages_tg_literal_def& l = g.literals[node.literal[k]];
        const uint8_t* base = g.data + l.data_offset;
        uint32_t next = 0;
        for (uint32_t i = 0; i < w; ++i) {
            const float t = float(i) / float(w - 1);
            float* out = texels + i * 4;
            if (type == AGES_TG_TYPE_GRADIENT) {
                const auto stop = [base](uint32_t s) {
                    ages_tg_gradient_stop v;
                    memcpy(&v, base + size_t(s) * sizeof(v), sizeof(v));
                    return v;
                };
                while (next < l.count && stop(next).position <= t) ++next;
                const ages_tg_gradient_stop a = stop(next ? next - 1 : 0);
                const ages_tg_gradient_stop b = stop(next < l.count ? next : l.count - 1);
                const float span = b.position - a.position;
                const float u = span > 0 && t > a.position ? (t - a.position) / span : 0;
                for (uint32_t c = 0; c < 4; ++c) out[c] = a.color[c] + (b.color[c] - a.color[c]) * u;
            } else {
                const auto key = [base](uint32_t s) {
                    ages_tg_curve_key v;
                    memcpy(&v, base + size_t(s) * sizeof(v), sizeof(v));
                    return v;
                };
                while (next < l.count && key(next).x <= t) ++next;
                const ages_tg_curve_key a = key(next ? next - 1 : 0);
                const ages_tg_curve_key b = key(next < l.count ? next : l.count - 1);
                const float span = b.x - a.x;
                float y = a.y;
                if (next && span > 0) {  // cubic Hermite between the two keys
                    const float u = (t - a.x) / span, u2 = u * u, u3 = u2 * u;
                    y = (2 * u3 - 3 * u2 + 1) * a.y + (u3 - 2 * u2 + u) * span * a.out_tangent +
                        (-2 * u3 + 3 * u2) * b.y + (u3 - u2) * span * b.in_tangent;
                }
                out[0] = out[1] = out[2] = y;
                out[3] = 1;
            }
        }
    }

    // The LUT resource for ramp input k, uploading it if no resource holds it.
    ages_result lut(uint64_t node_uid, const Node& node, uint32_t k, int32_t type, uint32_t* out_id)
    {
        uint32_t id = find_content(node.lut_hash[k], AGES_TG_LUT_WIDTH, 1, AGES_TG_FORMAT_RGBA32F);
        if (id != kNone) {
            keep(id, node.lut_hash[k], 1);
            *out_id = id;
            return AGES_OK;
        }
        ages_result r = acquire(AGES_TG_LUT_WIDTH, 1, AGES_TG_FORMAT_RGBA32F, &id);
        if (r != AGES_OK) return r;
        keep(id, node.lut_hash[k], 1);
        Array<float> texels(ctx.host, AGES_MEM_TEMP);
        if (!texels.resize(AGES_TG_LUT_WIDTH * 4)) return AGES_ERR_OUT_OF_MEMORY;
        bake_lut(node, k, type, texels.data());
        const uint32_t first = ctx.plan.passes.size();
        const PassSpec spec = {node_uid, 0, AGES_TG_PASS_UPLOAD, id, 0, {}};
        r = emit(spec, nullptr, texels.data(), AGES_TG_LUT_WIDTH * 16);
        if (r == AGES_OK) r = add_write(id, first, node.lut_hash[k]);
        *out_id = id;
        return r;
    }

    ages_result run_node(uint32_t index)
    {
        const ages_tg_node_def& n = g.nodes[index];
        Node& node = nodes[index];
        const OpEntry& op = ctx.catalog.ops[node.op];
        if ((node.op == OP_image && !ctx.image(node.ref_id)) || (node.op == OP_host_material && !node.ref_id))
            return AGES_TG_ERR_MISSING_IMAGE;

        ages_tg_constants constants;
        memset(static_cast<void*>(&constants), 0, sizeof(constants));
        constants.info[0] = node.seed;
        constants.info[1] = node.const_mask;
        constants.info[2] = node.variant;
        PassSpec spec = {n.uid, op.kernel_id, AGES_TG_PASS_KERNEL, kNone, op.input_count, {}};

        uint32_t luts = 0;  // bit k: input k is a LUT this node holds
        for (uint32_t k = 0; k < AGES_TG_MAX_OP_INPUTS; ++k) spec.inputs[k] = kNone;
        for (uint32_t k = 0; k < op.input_count; ++k) {
            const PinDef& def = ctx.catalog.pin(node.op, k);  // inputs are the first pins
            memcpy(&constants.const_value[k * 4], node.const_value[k], 16);
            if (node.lut_hash[k]) {
                const ages_result r = lut(n.uid, node, k, def.type, &spec.inputs[k]);
                if (r != AGES_OK) return r;
                luts |= 1u << k;
            } else if (node.input_node[k] != kNone) {
                spec.inputs[k] = nodes[node.input_node[k]].resource;
                if (format_channels(nodes[node.input_node[k]].format) == 1) constants.info[1] |= 1u << (8 + k);
            }
        }
        for (uint32_t i = 0; i < op.param_count; ++i) {
            const PinDef& def = ctx.catalog.pin(node.op, op.input_count + i);
            float* out = &constants.param[def.slot * 4];
            if (def.type == AGES_TG_TYPE_INT || def.type == AGES_TG_TYPE_BOOL || def.type == AGES_TG_TYPE_ENUM) {
                const uint32_t bits = uint32_t(int32_t(node.param[def.slot][0]));
                memcpy(out, &bits, 4);
            } else if (def.type != AGES_TG_TYPE_IMAGE_REF && def.type != AGES_TG_TYPE_HOST_REF) {
                memcpy(out, node.param[def.slot], 16);
            }
        }

        const uint32_t width = 1u << node.log2_width, height = 1u << node.log2_height;
        uint32_t out_id = kNone;
        ages_result r = acquire(width, height, node.format, &out_id);
        if (r != AGES_OK) return r;
        keep(out_id, node.hash, node.reads);
        node.resource = out_id;
        spec.output = out_id;
        const uint32_t first = ctx.plan.passes.size();

        if (node.op == OP_image) {
            const ages_tg_import_data source = {node.ref_id, node.ref_version};
            spec.kind = AGES_TG_PASS_IMPORT;
            spec.kernel_id = 0;
            r = emit(spec, nullptr, &source, sizeof(source));
        } else if (node.op == OP_host_material) {
            spec.kind = AGES_TG_PASS_HOST;
            spec.kernel_id = op.kind_id;
            r = emit(spec, &constants, &node.ref_id, 0);
        } else if (node.op == OP_blur) {
            r = blur(spec, constants, node);
        } else if (node.op == OP_distance) {
            r = distance(spec, constants, node);
        } else {
            r = emit(spec, &constants, nullptr, 0);
        }
        if (r != AGES_OK) return r;
        r = add_write(out_id, first, node.hash);
        if (r != AGES_OK) return r;

        for (uint32_t k = 0; k < op.input_count; ++k) {
            if (luts & (1u << k)) release(spec.inputs[k]);
            else if (node.input_node[k] != kNone) release(nodes[node.input_node[k]].resource);
        }
        return AGES_OK;
    }

    // A scratch resource: pinned until released, never reused for its content.
    ages_result transient(uint32_t width, uint32_t height, int32_t format, uint32_t* out_id)
    {
        const ages_result r = acquire(width, height, format, out_id);
        if (r == AGES_OK) work[*out_id].pins = 1;
        return r;
    }

    ages_result blur(const PassSpec& spec, ages_tg_constants constants, const Node& node)
    {
        const bool gray = format_channels(node.format) == 1;
        const uint32_t width = 1u << node.log2_width, height = 1u << node.log2_height;
        uint32_t temp = kNone;
        ages_result r = transient(width, height, gray ? AGES_TG_FORMAT_R16F : AGES_TG_FORMAT_RGBA16F, &temp);
        if (r != AGES_OK) return r;
        PassSpec p = spec;
        p.output = temp;
        uint32_t first = ctx.plan.passes.size();
        r = emit(p, &constants, nullptr, 0);
        if (r == AGES_OK) r = add_write(temp, first, 0);
        if (r != AGES_OK) return r;
        p = spec;
        p.inputs[0] = temp;
        constants.info[1] = gray ? 1u << 8 : 0;
        constants.info[3] = 1;
        r = emit(p, &constants, nullptr, 0);
        work[temp].pins = 0;
        return r;
    }

    // Jump flood: seed, one pass per halving step, resolve.
    ages_result distance(const PassSpec& spec, ages_tg_constants constants, const Node& node)
    {
        const uint32_t width = 1u << node.log2_width, height = 1u << node.log2_height;
        const uint32_t steps =
            uint32_t(node.log2_width > node.log2_height ? node.log2_width : node.log2_height);
        uint32_t temp[2] = {kNone, kNone};
        for (uint32_t i = 0; i < 2; ++i) {
            const ages_result r = transient(width, height, AGES_TG_FORMAT_RGBA32F, &temp[i]);
            if (r != AGES_OK) return r;
        }
        PassSpec p = spec;
        for (uint32_t pass = 0; pass <= steps + 1; ++pass) {
            constants.info[3] = pass;
            if (pass) {
                p.inputs[0] = temp[(pass - 1) & 1u];
                constants.info[1] = 0;
            }
            p.output = pass == steps + 1 ? spec.output : temp[pass & 1u];
            const uint32_t first = ctx.plan.passes.size();
            ages_result r = emit(p, &constants, nullptr, 0);
            if (r == AGES_OK && pass <= steps) r = add_write(p.output, first, 0);
            if (r != AGES_OK) return r;
        }
        work[temp[0]].pins = 0;
        work[temp[1]].pins = 0;
        return AGES_OK;
    }

    // ---- outputs ---------------------------------------------------------------

    ages_result add_output(uint32_t node_index, const ages_tg_output_def* def, uint32_t output_index)
    {
        const Node& node = nodes[node_index];
        const Node& source = nodes[node.canon];
        int32_t lw = source.log2_width, lh = source.log2_height, format = source.format;
        if (def) {
            if (def->log2_width) lw = def->log2_width;
            if (def->log2_height) lh = def->log2_height;
            if (def->format != AGES_TG_FORMAT_AUTO) format = def->format;
            limit_size(request.max_log2, &lw, &lh);
        }
        uint32_t id = source.resource;
        const uint32_t width = 1u << lw, height = 1u << lh;
        if (lw != source.log2_width || lh != source.log2_height || format != source.format) {
            // Resample into the output's own size or format with tg_import.
            uint64_t h = mix(kHashStart, "resample", 8);
            h = mix_value(h, source.hash);
            h = mix_value(h, lw);
            h = mix_value(h, lh);
            h = nonzero(mix_value(h, format));
            id = find_content(h, width, height, format);
            if (id != kNone) {
                keep(id, h, 1);
            } else {
                const ages_result r = acquire(width, height, format, &id);
                if (r != AGES_OK) return r;
                keep(id, h, 1);
                PassSpec spec = {g.nodes[node.canon].uid, ages_name_id("tg_import"), AGES_TG_PASS_KERNEL, id, 1, {}};
                for (uint32_t k = 0; k < AGES_TG_MAX_OP_INPUTS; ++k) spec.inputs[k] = kNone;
                spec.inputs[0] = source.resource;
                ages_tg_constants constants;
                memset(static_cast<void*>(&constants), 0, sizeof(constants));
                if (format_channels(source.format) == 1) constants.info[1] = 1u << 8;
                const uint32_t first = ctx.plan.passes.size();
                ages_result e = emit(spec, &constants, nullptr, 0);
                if (e == AGES_OK) e = add_write(id, first, h);
                if (e != AGES_OK) return e;
            }
        }
        ages_tg_plan_output out;
        memset(static_cast<void*>(&out), 0, sizeof(out));
        out.node_uid = g.nodes[node_index].uid;
        out.output_index = output_index;
        out.name_id = def ? def->name_id : 0;
        out.resource_id = id;
        out.width = width;
        out.height = height;
        out.format = format;
        out.flags = def ? def->flags : 0;
        return ctx.plan.outputs.push(out) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }

    uint32_t node_of_uid(uint64_t uid) const
    {
        for (uint32_t i = 0; i < g.header->node_count; ++i)
            if (g.nodes[i].uid == uid) return i;
        return kNone;
    }

    // ---- the whole plan ----------------------------------------------------------

    ages_result build(ages_tg_plan_info* info)
    {
        const ages_tg_graph_header& h = *g.header;
        if (!nodes.resize(h.node_count) || !work.append(ctx.pool.data(), ctx.pool.size()))
            return AGES_ERR_OUT_OF_MEMORY;
        for (Resource& r : work) {
            r.pins = 0;
            if (r.alive) used_bytes += resource_bytes(r.width, r.height, r.format);
        }
        peak_bytes = used_bytes;
        for (uint32_t i = 0; i < h.node_count; ++i) {
            nodes[i].op = ctx.catalog.find(g.nodes[i].op_kind);
            nodes[i].canon = kNone;
            nodes[i].resource = kNone;
        }

        // Roots: requested outputs and preview nodes.
        const uint64_t mask = request.output_mask ? request.output_mask : ~0ull;
        for (uint32_t i = 0; i < h.output_count; ++i)
            if (mask & (1ull << i)) nodes[g.outputs[i].node].reach = 1;
        for (uint32_t i = 0; i < request.preview_count; ++i) {
            const uint32_t at = node_of_uid(request.preview_nodes[i]);
            if (at == kNone) return AGES_ERR_NOT_FOUND;
            nodes[at].reach = 1;
        }
        for (uint32_t o = h.node_count; o > 0; --o) {
            const ages_tg_node_def& n = g.nodes[g.order[o - 1]];
            if (!nodes[g.order[o - 1]].reach) continue;
            for (uint32_t pin = 0; pin < n.binding_count; ++pin) {
                const ages_tg_binding_def& b = g.bindings[n.binding_begin + pin];
                if (b.kind == AGES_TG_BIND_EDGE) nodes[b.a].reach = 1;
            }
        }

        // Resolve, merging nodes with identical content.
        HashMap64 by_hash(ctx.host);
        for (uint32_t o = 0; o < h.node_count; ++o) {
            const uint32_t i = g.order[o];
            if (!nodes[i].reach) continue;
            const ages_result r = resolve(i);
            if (r != AGES_OK) return r;
            if (!by_hash.find(nodes[i].hash, &nodes[i].canon)) {
                nodes[i].canon = i;
                if (!by_hash.set(nodes[i].hash, i)) return AGES_ERR_OUT_OF_MEMORY;
            }
        }

        // What must run: walk from the roots back; a cached result needs no inputs.
        for (uint32_t i = 0; i < h.output_count; ++i) {
            if (!(mask & (1ull << i))) continue;
            Node& n = nodes[nodes[g.outputs[i].node].canon];
            n.need = 1;
            ++n.reads;
        }
        for (uint32_t i = 0; i < request.preview_count; ++i) {
            Node& n = nodes[nodes[node_of_uid(request.preview_nodes[i])].canon];
            n.need = 1;
            ++n.reads;
        }
        uint32_t needed = 0, reused = 0;
        for (uint32_t o = h.node_count; o > 0; --o) {
            const uint32_t i = g.order[o - 1];
            Node& node = nodes[i];
            if (!node.need || node.canon != i) continue;
            ++needed;
            node.resource = find_content(node.hash, 1u << node.log2_width, 1u << node.log2_height, node.format);
            if (node.resource != kNone) {
                ++reused;
                continue;
            }
            node.compute = 1;
            for (uint32_t k = 0; k < ctx.catalog.ops[node.op].input_count; ++k) {
                if (node.input_node[k] == kNone) continue;
                nodes[node.input_node[k]].need = 1;
                ++nodes[node.input_node[k]].reads;
            }
        }

        // Pin cached results before anything is allocated, so none is evicted.
        for (uint32_t i = 0; i < h.node_count; ++i) {
            Node& node = nodes[i];
            if (node.need && node.canon == i && !node.compute) keep(node.resource, node.hash, node.reads);
        }
        for (uint32_t o = 0; o < h.node_count; ++o) {
            const uint32_t i = g.order[o];
            if (!nodes[i].need || nodes[i].canon != i || !nodes[i].compute) continue;
            const ages_result r = run_node(i);
            if (r != AGES_OK) return r;
        }

        for (uint32_t i = 0; i < h.output_count; ++i) {
            if (!(mask & (1ull << i))) continue;
            const ages_result r = add_output(g.outputs[i].node, &g.outputs[i], i);
            if (r != AGES_OK) return r;
        }
        for (uint32_t i = 0; i < request.preview_count; ++i) {
            const ages_result r = add_output(node_of_uid(request.preview_nodes[i]), nullptr, kNone);
            if (r != AGES_OK) return r;
        }

        info->resource_op_count = ctx.plan.ops.size();
        info->pass_count = ctx.plan.passes.size();
        info->output_count = ctx.plan.outputs.size();
        info->data_bytes = ctx.plan.data.size() * 8u;
        info->nodes_needed = needed;
        info->nodes_reused = reused;
        info->pool_bytes = used_bytes;
        info->peak_bytes = peak_bytes;
        return AGES_OK;
    }
};

void clear_plan(Plan& p)
{
    p.open = false;
    p.committed = 0;
    p.ops.clear();
    p.passes.clear();
    p.data.clear();
    p.outputs.clear();
    p.writes.clear();
}

Plan* open_plan(ages_plugin_ctx* ctx, uint64_t serial)
{
    return ctx && ctx->plan.open && ctx->plan.serial == serial ? &ctx->plan : nullptr;
}
ages_result no_plan(ages_plugin_ctx* ctx) { return ctx ? AGES_TG_ERR_NO_PLAN : AGES_ERR_INVALID_ARG; }

}  // namespace

ages_result AGES_CALL plan_begin(ages_plugin_ctx* ctx, ages_tg_instance instance,
                                 const ages_tg_plan_request* request, ages_tg_plan_info* out)
{
    if (!ctx || !request || !out || request->size < sizeof(*request) || out->size < sizeof(*out))
        return AGES_ERR_INVALID_ARG;
    if (request->version != AGES_TG_PLAN_REQUEST_VERSION) return AGES_ERR_VERSION;
    if (request->preview_count > AGES_TG_MAX_PREVIEWS || (request->preview_count && !request->preview_nodes) ||
        request->max_log2 < 0 || request->max_log2 > AGES_TG_MAX_SIZE_LOG2 ||
        (request->max_log2 && request->max_log2 < AGES_TG_MIN_SIZE_LOG2))
        return AGES_ERR_INVALID_ARG;
    if (ctx->plan.open) return AGES_TG_ERR_PLAN_OPEN;
    const Instance* inst = ctx->instance(instance);
    if (!inst) return AGES_ERR_INVALID_HANDLE;
    const Graph* g = ctx->graph(inst->graph_id);
    if (!g || inst->values.size() != g->header->param_count) return AGES_ERR_STATE;

    clear_plan(ctx->plan);
    ages_tg_plan_info info;
    memset(static_cast<void*>(&info), 0, sizeof(info));
    Builder builder(*ctx, *g, *inst, *request);
    const ages_result r = builder.build(&info);
    if (r != AGES_OK) {
        clear_plan(ctx->plan);
        return r;
    }
    ctx->pool.swap(builder.work);
    ctx->plan.open = true;
    ctx->plan.serial = ctx->next_serial++;
    ctx->plan.instance = instance.id;
    ctx->plan.graph_id = inst->graph_id;
    info.size = sizeof(info);
    info.version = AGES_TG_PLAN_INFO_VERSION;
    info.serial = ctx->plan.serial;
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL plan_resource_ops(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                        ages_tg_resource_op* out)
{
    const Plan* p = open_plan(ctx, serial);
    return p ? copy_range(p->ops.data(), p->ops.size(), first, count, out) : no_plan(ctx);
}

ages_result AGES_CALL plan_passes(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                  ages_tg_pass* out)
{
    const Plan* p = open_plan(ctx, serial);
    return p ? copy_range(p->passes.data(), p->passes.size(), first, count, out) : no_plan(ctx);
}

ages_result AGES_CALL plan_data(ages_plugin_ctx* ctx, uint64_t serial, const void** out_data, uint64_t* out_size)
{
    const Plan* p = open_plan(ctx, serial);
    if (!p) return no_plan(ctx);
    if (!out_data || !out_size) return AGES_ERR_INVALID_ARG;
    *out_data = p->data.data();
    *out_size = uint64_t(p->data.size()) * 8u;
    return AGES_OK;
}

ages_result AGES_CALL plan_outputs(ages_plugin_ctx* ctx, uint64_t serial, uint32_t first, uint32_t count,
                                   ages_tg_plan_output* out)
{
    const Plan* p = open_plan(ctx, serial);
    return p ? copy_range(p->outputs.data(), p->outputs.size(), first, count, out) : no_plan(ctx);
}

ages_result AGES_CALL plan_commit(ages_plugin_ctx* ctx, uint64_t serial, uint32_t passes_done)
{
    Plan* p = open_plan(ctx, serial);
    if (!p) return no_plan(ctx);
    if (passes_done < p->committed || passes_done > p->passes.size()) return AGES_ERR_INVALID_ARG;
    p->committed = passes_done;
    // Writes are in pass order, so the last one that has started wins. A write
    // that is only partly done leaves nothing usable in its resource.
    for (const Write& w : p->writes)
        if (w.first_pass < passes_done) ctx->pool[w.resource].hash = w.end_pass <= passes_done ? w.hash : 0;
    return AGES_OK;
}

ages_result AGES_CALL plan_end(ages_plugin_ctx* ctx, uint64_t serial, uint32_t flags)
{
    Plan* p = open_plan(ctx, serial);
    if (!p) return no_plan(ctx);
    if (!(flags & AGES_TG_END_CANCEL) && p->committed != p->passes.size()) return AGES_ERR_STATE;
    clear_plan(*p);
    return AGES_OK;
}

ages_result AGES_CALL cache_set_budget(ages_plugin_ctx* ctx, uint64_t budget_bytes, uint32_t tile_log2)
{
    if (!ctx || !budget_bytes || tile_log2 < 6 || tile_log2 > AGES_TG_MAX_SIZE_LOG2) return AGES_ERR_INVALID_ARG;
    ctx->budget = budget_bytes;
    ctx->tile_log2 = tile_log2;
    return AGES_OK;
}

ages_result AGES_CALL cache_info(ages_plugin_ctx* ctx, ages_tg_cache_info* out)
{
    if (!ctx || !out || out->size < sizeof(*out)) return AGES_ERR_INVALID_ARG;
    ages_tg_cache_info info;
    memset(static_cast<void*>(&info), 0, sizeof(info));
    info.size = sizeof(info);
    info.version = AGES_TG_CACHE_INFO_VERSION;
    info.budget_bytes = ctx->budget;
    for (const Resource& r : ctx->pool) {
        if (!r.alive) continue;
        info.used_bytes += resource_bytes(r.width, r.height, r.format);
        ++info.resource_count;
        if (r.hash) ++info.committed_count;
    }
    *out = info;
    return AGES_OK;
}

ages_result AGES_CALL cache_invalidate(ages_plugin_ctx* ctx)
{
    if (!ctx) return AGES_ERR_INVALID_ARG;
    clear_plan(ctx->plan);
    ctx->pool.clear();
    return AGES_OK;
}

}  // namespace tg
}  // namespace ages

// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusDeformer.cpp
//           (Compile, CompileNodeGraphToComputeGraphs),
//           Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/OptimusNodeGraph.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Graph passes on flat arrays: loop bodies, live kernels, order, the
// setup/update split, buffers and copy kernels; one dispatch per kernel (per
// loop iteration). Changes: no sub-graphs (the host flattens them), loop pins
// pair by position, loop buffers ping-pong, no nested loops.

#include <string.h>

#include "ages/epic/ages_deform_compile.h"
#include "ages/epic/ages_deform_epic.h"

namespace ages {
namespace deform {
namespace epic {

void diagnose(Array<ages_deform_diagnostic>& diagnostics, int32_t severity, int32_t code, uint32_t node_id,
              uint32_t pin_id, const char* message, const char* detail, uint32_t detail_length)
{
    ages_deform_diagnostic d;
    memset(&d, 0, sizeof d);
    d.severity = severity;
    d.code = code;
    d.node_id = node_id;
    d.pin_id = pin_id;
    uint32_t at = 0;
    for (; *message && at + 1 < sizeof(d.message); ++message) d.message[at++] = *message;
    for (uint32_t i = 0; detail && i < detail_length && at + 1 < sizeof(d.message); ++i) d.message[at++] = detail[i];
    diagnostics.push(d);
}

namespace {

constexpr uint32_t NONE = 0xFFFFFFFFu;
constexpr uint32_t kMaxDepth = 64;  // value chains through terminals and resources
const char kCopyRead[] = "AgesCopyRead";
const char kCopyWrite[] = "AgesCopyWrite";
const char kCopyIndexed[] = "AgesCopyWrite(Index, AgesCopyRead(Index));";
const char kCopySingle[] = "AgesCopyWrite(AgesCopyRead());";

uint32_t name_hash(const char* text, uint32_t length)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < length; ++i) {
        h ^= static_cast<uint8_t>(text[i]);
        h *= 16777619u;
    }
    return h;
}

struct Compiler {
    Host host;
    const ages_deform_graph_desc& d;
    Program& p;
    Array<ages_deform_diagnostic>& diags;
    Array<uint32_t> pin_node;     // per pin
    Array<uint32_t> pin_source;   // per input pin: the linked output pin
    Array<uint32_t> loop_of;      // per node: its loop's entry node
    Array<uint8_t> live;          // per node
    Array<uint8_t> varying;       // per kernel node: must run every frame
    Array<uint8_t> done;          // per node: scheduled
    Array<uint32_t> pin_buffer;   // 2 per output pin (loop parity)
    Array<uint32_t> res_buffer;   // per resource
    Array<uint32_t> mask_buffer;  // per node
    Array<uint8_t> setup_writes;  // per buffer
    Array<uint8_t> frame_reads;   // per buffer
    uint32_t morph_buffer = NONE;
    bool out_of_memory = false;
    bool failed = false;

    Compiler(Host h, const ages_deform_graph_desc& desc, Program& program, Array<ages_deform_diagnostic>& out)
        : host(h), d(desc), p(program), diags(out)
    {
    }

    const ages_deform_node& node_of(uint32_t pin) const { return d.nodes[pin_node[pin]]; }
    const char* str(uint32_t offset) const { return d.text + offset; }
    bool pin_named(uint32_t pin, const char* name) const
    {
        const ages_deform_pin& x = d.pins[pin];
        return strlen(name) == x.name_length && memcmp(str(x.name_offset), name, x.name_length) == 0;
    }
    void error(int32_t code, uint32_t node_id, uint32_t pin_id, const char* message)
    {
        diagnose(diags, AGES_DEFORM_SEVERITY_ERROR, code, node_id, pin_id, message);
        failed = true;
    }

    bool init()
    {
        Array<uint32_t>* words[] = {&pin_node, &pin_source, &loop_of, &pin_buffer, &res_buffer, &mask_buffer};
        for (Array<uint32_t>* a : words) a->init(host, AGES_MEM_TEMP);
        Array<uint8_t>* bytes[] = {&live, &varying, &done, &setup_writes, &frame_reads};
        for (Array<uint8_t>* a : bytes) a->init(host, AGES_MEM_TEMP);
        if (!pin_node.resize(d.pin_count) || !pin_source.resize(d.pin_count) || !loop_of.resize(d.node_count) ||
            !live.resize(d.node_count) || !varying.resize(d.node_count) || !done.resize(d.node_count) ||
            !pin_buffer.resize(d.pin_count * 2u) || !res_buffer.resize(d.resource_count) ||
            !mask_buffer.resize(d.node_count))
            return false;
        for (uint32_t i = 0; i < d.pin_count; ++i) pin_source[i] = NONE;
        for (uint32_t i = 0; i < d.pin_count * 2u; ++i) pin_buffer[i] = NONE;
        for (uint32_t i = 0; i < d.resource_count; ++i) res_buffer[i] = NONE;
        for (uint32_t i = 0; i < d.node_count; ++i) loop_of[i] = mask_buffer[i] = NONE;
        for (uint32_t n = 0; n < d.node_count; ++n)
            for (uint32_t i = 0; i < d.nodes[n].pin_count; ++i) pin_node[d.nodes[n].first_pin + i] = n;
        for (uint32_t l = 0; l < d.link_count; ++l) pin_source[d.links[l].to_pin] = d.links[l].from_pin;
        for (uint32_t i = 0; i < d.variable_count; ++i) {
            const ages_deform_variable& v = d.variables[i];
            ProgramVariable out;
            memset(&out, 0, sizeof out);
            out.name_id = v.name_id;
            out.type = v.type;
            const uint32_t n = v.name_length < sizeof(out.name) - 1 ? v.name_length : sizeof(out.name) - 1;
            memcpy(out.name, str(v.name_offset), n);
            memcpy(out.value, v.value, sizeof out.value);
            if (!p.variables.push(out)) return false;
        }
        return true;
    }

    // ---- loops -------------------------------------------------------------
    bool is_index_pin(uint32_t pin) const
    {
        return d.pins[pin].direction == AGES_DEFORM_PIN_OUTPUT && node_of(pin).kind == AGES_DEFORM_NODE_LOOP_ENTRY &&
               (pin_named(pin, "Index") || pin_named(pin, "Count"));
    }
    // The pin of `node` with the same pairing position as `pin` (of its partner
    // terminal, or the other side of the same one), or NONE.
    uint32_t paired(uint32_t pin, uint32_t node, int32_t direction) const
    {
        const ages_deform_node& from = node_of(pin);
        uint32_t slot = 0;
        for (uint32_t i = from.first_pin; i < pin; ++i)
            if (d.pins[i].direction == d.pins[pin].direction && !is_index_pin(i)) ++slot;
        const ages_deform_node& to = d.nodes[node];
        for (uint32_t i = to.first_pin; i < to.first_pin + to.pin_count; ++i) {
            if (d.pins[i].direction != direction || is_index_pin(i)) continue;
            if (slot-- == 0) return i;
        }
        return NONE;
    }

    // Spreads `mark` along links from the marked nodes, not past `stop`.
    void spread(Array<uint8_t>& mark, uint32_t stop, bool forward)
    {
        for (bool changed = true; changed;) {
            changed = false;
            for (uint32_t l = 0; l < d.link_count; ++l) {
                const uint32_t a = pin_node[d.links[l].from_pin];
                const uint32_t b = pin_node[d.links[l].to_pin];
                const uint32_t from = forward ? a : b;
                const uint32_t to = forward ? b : a;
                if (mark[from] && !mark[to] && from != stop) {
                    mark[to] = 1;
                    changed = true;
                }
            }
        }
    }

    bool find_loops()
    {
        Array<uint8_t> after(host, AGES_MEM_TEMP);
        Array<uint8_t> before(host, AGES_MEM_TEMP);
        for (uint32_t entry = 0; entry < d.node_count; ++entry) {
            if (d.nodes[entry].kind != AGES_DEFORM_NODE_LOOP_ENTRY) continue;
            const uint32_t ret = d.nodes[entry].pair_node;
            after.clear();
            before.clear();
            if (!after.resize(d.node_count) || !before.resize(d.node_count)) return false;
            after[entry] = 1;
            before[ret] = 1;
            spread(after, ret, true);
            spread(before, entry, false);
            for (uint32_t n = 0; n < d.node_count; ++n) {
                if (n == entry || n == ret || !after[n]) continue;
                const ages_deform_node& x = d.nodes[n];
                if (x.kind == AGES_DEFORM_NODE_LOOP_ENTRY || x.kind == AGES_DEFORM_NODE_LOOP_RETURN) {
                    error(AGES_DEFORM_DIAG_LOOP, x.id, 0, "Nested loops are not supported");
                } else if (x.kind == AGES_DEFORM_NODE_KERNEL) {
                    if (!before[n])
                        error(AGES_DEFORM_DIAG_LOOP, x.id, 0, "A loop body result must reach the loop return");
                    else
                        loop_of[n] = entry;
                }
            }
        }
        return true;
    }

    // ---- dependencies ------------------------------------------------------
    uint32_t graph_of(uint32_t n) const
    {
        for (uint32_t g = 0; g < d.graph_count; ++g)
            if (n >= d.graphs[g].first_node && n - d.graphs[g].first_node < d.graphs[g].node_count) return g;
        return NONE;
    }
    // Another node of the same resource as `n` whose output is linked.
    bool read_elsewhere(uint32_t n) const
    {
        for (uint32_t l = 0; l < d.link_count; ++l) {
            const uint32_t m = pin_node[d.links[l].from_pin];
            if (m != n && d.nodes[m].kind == AGES_DEFORM_NODE_RESOURCE && d.nodes[m].ref_index == d.nodes[n].ref_index)
                return true;
        }
        return false;
    }
    // Kernel nodes that produce the value of output pin `pin`. `back` includes
    // the value carried from one loop iteration to the next.
    void producers(uint32_t pin, bool back, uint32_t depth, Array<uint32_t>& out)
    {
        if (pin == NONE || depth > kMaxDepth) return;
        const uint32_t n = pin_node[pin];
        const ages_deform_node& x = d.nodes[n];
        auto follow = [&](uint32_t input) {
            if (input != NONE) producers(pin_source[input], back, depth + 1, out);
        };
        if (x.kind == AGES_DEFORM_NODE_KERNEL) {
            for (uint32_t existing : out)
                if (existing == n) return;
            if (!out.push(n)) out_of_memory = true;
        } else if (x.kind == AGES_DEFORM_NODE_RESOURCE) {
            bool fed = false;
            for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
                if (d.pins[i].direction != AGES_DEFORM_PIN_INPUT || pin_source[i] == NONE) continue;
                fed = true;
                follow(i);
            }
            // A read-only node of a transient resource depends on the nodes of the
            // same graph that write it. A persistent one reads the old contents.
            if (fed || (d.resources[x.ref_index].flags & AGES_DEFORM_RESOURCE_PERSISTENT)) return;
            for (uint32_t m = 0; m < d.node_count; ++m) {
                const ages_deform_node& w = d.nodes[m];
                if (m == n || w.kind != AGES_DEFORM_NODE_RESOURCE || w.ref_index != x.ref_index ||
                    graph_of(m) != graph_of(n))
                    continue;
                for (uint32_t i = w.first_pin; i < w.first_pin + w.pin_count; ++i)
                    if (d.pins[i].direction == AGES_DEFORM_PIN_INPUT) follow(i);
            }
        } else if (x.kind == AGES_DEFORM_NODE_LOOP_ENTRY && !is_index_pin(pin)) {
            follow(paired(pin, n, AGES_DEFORM_PIN_INPUT));
            if (back) follow(paired(pin, x.pair_node, AGES_DEFORM_PIN_INPUT));
        } else if (x.kind == AGES_DEFORM_NODE_LOOP_RETURN) {
            follow(paired(pin, n, AGES_DEFORM_PIN_INPUT));
            follow(paired(pin, x.pair_node, AGES_DEFORM_PIN_INPUT));
        }
    }

    void node_inputs(uint32_t n, bool back, Array<uint32_t>& out)
    {
        out.clear();
        const ages_deform_node& x = d.nodes[n];
        for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i)
            if (d.pins[i].direction == AGES_DEFORM_PIN_INPUT) producers(pin_source[i], back, 0, out);
    }

    bool is_terminal(uint32_t n) const
    {
        const ages_deform_node& x = d.nodes[n];
        if (x.kind == AGES_DEFORM_NODE_INTERFACE && x.di == AGES_DEFORM_DI_OUTPUT) return true;
        return x.kind == AGES_DEFORM_NODE_RESOURCE &&
               ((d.resources[x.ref_index].flags & AGES_DEFORM_RESOURCE_PERSISTENT) != 0 || read_elsewhere(n));
    }

    void find_live()
    {
        Array<uint32_t> queue(host, AGES_MEM_TEMP);
        Array<uint32_t> inputs(host, AGES_MEM_TEMP);
        for (uint32_t n = 0; n < d.node_count; ++n)
            if (is_terminal(n) && !queue.push(n)) out_of_memory = true;
        for (uint32_t head = 0; head < queue.size(); ++head) {
            node_inputs(queue[head], true, inputs);
            for (uint32_t k : inputs) {
                if (live[k]) continue;
                live[k] = 1;
                if (!queue.push(k)) out_of_memory = true;
            }
        }
    }

    // ---- values ------------------------------------------------------------
    uint32_t new_buffer(uint32_t name_id, int32_t type, uint32_t flags, uint32_t domain_offset,
                        uint32_t domain_length, uint32_t node_id, uint32_t pin_id)
    {
        ProgramBuffer b;
        memset(&b, 0, sizeof b);
        b.name_id = name_id;
        b.type = type;
        b.stride = type_size(type);
        b.flags = flags;
        if (domain_parse(str(domain_offset), domain_length, p.expr_ops, &b.count) != AGES_OK)
            error(AGES_DEFORM_DIAG_EXPRESSION, node_id, pin_id, "Bad data domain");
        const uint32_t index = p.buffers.size();
        if (!p.buffers.push(b) || !setup_writes.push(0) || !frame_reads.push(0)) out_of_memory = true;
        return index;
    }

    uint32_t output_buffer(uint32_t pin, uint32_t iteration)
    {
        const uint32_t parity = loop_of[pin_node[pin]] == NONE ? 0u : iteration & 1u;
        uint32_t& slot = pin_buffer[pin * 2u + parity];
        if (slot == NONE) {
            const ages_deform_pin& x = d.pins[pin];
            slot = new_buffer(x.id, x.type, 0, x.domain_offset, x.domain_length, node_of(pin).id, x.id);
        }
        return slot;
    }

    uint32_t resource_buffer(uint32_t resource)
    {
        uint32_t& slot = res_buffer[resource];
        if (slot == NONE) {
            const ages_deform_resource& r = d.resources[resource];
            const uint32_t flags = (r.flags & AGES_DEFORM_RESOURCE_PERSISTENT)
                                       ? (AGES_DEFORM_BUFFER_PERSISTENT | AGES_DEFORM_BUFFER_ZERO_INIT)
                                       : 0u;
            slot = new_buffer(name_hash(str(r.name_offset), r.name_length), r.type, flags, r.domain_offset,
                              r.domain_length, r.id, 0);
        }
        return slot;
    }

    // Value of "key=..." in a node's params ("a=1;b=2"). False if absent.
    bool param(const ages_deform_node& x, const char* key, const char** value, uint32_t* length) const
    {
        const char* s = str(x.params_offset);
        const uint32_t n = x.params_length;
        const uint32_t k = static_cast<uint32_t>(strlen(key));
        for (uint32_t at = 0; at < n;) {
            uint32_t end = at;
            while (end < n && s[end] != ';') ++end;
            if (end - at > k && memcmp(s + at, key, k) == 0 && s[at + k] == '=') {
                *value = s + at + k + 1;
                *length = end - at - k - 1;
                return true;
            }
            at = end + 1;
        }
        return false;
    }

    // Up to 16 comma-separated constant expressions; int types keep bit patterns.
    uint32_t literal(const char* text, uint32_t length, int32_t type, uint32_t node_id)
    {
        float v[16] = {};
        Array<ExprOp> ops(host, AGES_MEM_TEMP);
        uint32_t at = 0;
        for (uint32_t i = 0; i < 16 && at < length; ++i) {
            uint32_t end = at;
            while (end < length && text[end] != ',') ++end;
            ops.clear();
            if (expr_parse(text + at, end - at, nullptr, 0, ops, nullptr) != AGES_OK)
                error(AGES_DEFORM_DIAG_EXPRESSION, node_id, 0, "Bad constant value");
            float f = expr_eval(ops.data(), ops.size(), nullptr, 0);
            if (type_is_integer(type)) {
                const int32_t whole = f >= -2147483520.0f && f <= 2147483520.0f ? static_cast<int32_t>(f) : 0;
                memcpy(&f, &whole, sizeof f);
            }
            v[i] = f;
            at = end + 1;
        }
        const uint32_t index = p.literals.size() / 16u;
        if (!p.literals.append(v, 16)) out_of_memory = true;
        return index;
    }

    uint32_t number_literal(uint32_t value, int32_t type)
    {
        float v[16] = {};
        if (type_is_integer(type))
            memcpy(&v[0], &value, sizeof value);
        else
            v[0] = static_cast<float>(value);
        const uint32_t index = p.literals.size() / 16u;
        if (!p.literals.append(v, 16)) out_of_memory = true;
        return index;
    }

    uint32_t interface_buffer(uint32_t n)
    {
        const ages_deform_node& x = d.nodes[n];
        if (x.di == AGES_DEFORM_DI_MORPH) {
            if (morph_buffer == NONE) {
                ProgramBuffer b;
                memset(&b, 0, sizeof b);
                b.name_id = name_hash("morph_weights", 13);
                b.type = AGES_DEFORM_TYPE_FLOAT;
                b.stride = 4;
                b.flags = AGES_DEFORM_BUFFER_HOST_UPLOAD;
                static const char kMorph[] = "Morph";
                if (domain_parse(kMorph, 5, p.expr_ops, &b.count) != AGES_OK) out_of_memory = true;
                morph_buffer = p.buffers.size();
                if (!p.buffers.push(b) || !setup_writes.push(0) || !frame_reads.push(0)) out_of_memory = true;
            }
            return morph_buffer;
        }
        if (x.di != AGES_DEFORM_DI_MASK) return 0;
        if (mask_buffer[n] == NONE) {
            const char* name = "";
            uint32_t length = 0;
            if (!param(x, "mask", &name, &length)) error(AGES_DEFORM_DIAG_BAD_INPUT, x.id, 0, "Mask has no name");
            ProgramBuffer b;
            memset(&b, 0, sizeof b);
            b.name_id = name_hash(name, length);
            b.type = AGES_DEFORM_TYPE_FLOAT;
            b.stride = 4;
            b.flags = AGES_DEFORM_BUFFER_HOST_UPLOAD;
            if (domain_parse("Vertex", 6, p.expr_ops, &b.count) != AGES_OK) out_of_memory = true;
            mask_buffer[n] = p.buffers.size();
            if (!p.buffers.push(b) || !setup_writes.push(0) || !frame_reads.push(0) ||
                !p.masks.push(ProgramMask{b.name_id, mask_buffer[n]}))
                out_of_memory = true;
        }
        return mask_buffer[n];
    }

    // The value of output pin `pin` as seen in loop iteration `iteration`.
    Source resolve(uint32_t pin, uint32_t iteration, uint32_t depth)
    {
        Source s = {SRC_NONE, 0, 0, 0};
        if (pin == NONE || depth > kMaxDepth) return s;
        const uint32_t n = pin_node[pin];
        const ages_deform_node& x = d.nodes[n];
        const ages_deform_pin& xp = d.pins[pin];
        auto via = [&](uint32_t input, uint32_t at) {
            return input == NONE ? s : resolve(pin_source[input], at, depth + 1);
        };
        switch (x.kind) {
            case AGES_DEFORM_NODE_KERNEL:
                s.kind = SRC_BUFFER;
                s.index = output_buffer(pin, iteration);
                break;
            case AGES_DEFORM_NODE_INTERFACE:
                s.kind = SRC_DI;
                s.node = n;
                s.function = pin;
                s.index = interface_buffer(n);
                p.di_mask |= 1u << x.di;
                break;
            case AGES_DEFORM_NODE_CONSTANT: {
                const char* value = "";
                uint32_t length = 0;
                param(x, "value", &value, &length);
                s.kind = SRC_LITERAL;
                s.index = literal(value, length, xp.type, x.id);
                break;
            }
            case AGES_DEFORM_NODE_VARIABLE:
                s.kind = SRC_VARIABLE;
                s.index = x.ref_index;
                break;
            case AGES_DEFORM_NODE_RESOURCE:
                s.kind = SRC_BUFFER;
                s.index = resource_buffer(x.ref_index);
                break;
            case AGES_DEFORM_NODE_LOOP_ENTRY:
                if (is_index_pin(pin)) {
                    const uint32_t count = d.nodes[x.pair_node].loop_count;
                    s.kind = SRC_LITERAL;
                    s.index = number_literal(pin_named(pin, "Index") ? iteration : count, xp.type);
                } else if (iteration == 0) {
                    return via(paired(pin, n, AGES_DEFORM_PIN_INPUT), 0);
                } else {
                    return via(paired(pin, x.pair_node, AGES_DEFORM_PIN_INPUT), iteration - 1);
                }
                break;
            case AGES_DEFORM_NODE_LOOP_RETURN:
                if (x.loop_count == 0) return via(paired(pin, x.pair_node, AGES_DEFORM_PIN_INPUT), 0);
                return via(paired(pin, n, AGES_DEFORM_PIN_INPUT), x.loop_count - 1);
            default: break;
        }
        return s;
    }

    // ---- mutability --------------------------------------------------------
    bool pin_varies(uint32_t pin, uint32_t depth)
    {
        if (pin == NONE || depth > kMaxDepth) return false;
        const uint32_t n = pin_node[pin];
        const ages_deform_node& x = d.nodes[n];
        auto via = [&](uint32_t input) { return input != NONE && pin_varies(pin_source[input], depth + 1); };
        switch (x.kind) {
            case AGES_DEFORM_NODE_KERNEL: return varying[n] != 0;
            case AGES_DEFORM_NODE_VARIABLE: return true;
            case AGES_DEFORM_NODE_INTERFACE:
                return x.di == AGES_DEFORM_DI_SKIN || x.di == AGES_DEFORM_DI_MORPH || x.di == AGES_DEFORM_DI_MASK ||
                       x.di == AGES_DEFORM_DI_SCENE || x.di == AGES_DEFORM_DI_COMPONENT;
            case AGES_DEFORM_NODE_RESOURCE: {
                if (d.resources[x.ref_index].flags & AGES_DEFORM_RESOURCE_PERSISTENT) return true;
                for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i)
                    if (d.pins[i].direction == AGES_DEFORM_PIN_INPUT && via(i)) return true;
                return false;
            }
            case AGES_DEFORM_NODE_LOOP_ENTRY:
                return !is_index_pin(pin) && via(paired(pin, n, AGES_DEFORM_PIN_INPUT));
            case AGES_DEFORM_NODE_LOOP_RETURN:
                return via(paired(pin, n, AGES_DEFORM_PIN_INPUT)) || via(paired(pin, x.pair_node, AGES_DEFORM_PIN_INPUT));
            default: return false;
        }
    }

    // `order` lists a graph's kernels in dependency order.
    void find_varying(const Array<uint32_t>& order)
    {
        // Twice, so a value carried round a loop reaches the start of its body.
        for (uint32_t pass = 0; pass < 2; ++pass) {
            for (uint32_t n : order) {
                const ages_deform_node& x = d.nodes[n];
                for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
                    if (d.pins[i].direction == AGES_DEFORM_PIN_INPUT) {
                        if (pin_varies(pin_source[i], 0)) varying[n] = 1;
                        continue;
                    }
                    for (uint32_t l = 0; l < d.link_count; ++l) {
                        if (d.links[l].from_pin != i) continue;
                        const ages_deform_node& to = node_of(d.links[l].to_pin);
                        // Writers of the vertex buffer or persistent data run every frame.
                        if (is_terminal(pin_node[d.links[l].to_pin]) &&
                            (to.kind == AGES_DEFORM_NODE_INTERFACE || to.kind == AGES_DEFORM_NODE_RESOURCE))
                            varying[n] = 1;
                    }
                }
            }
            // A loop body runs as a unit.
            for (uint32_t a : order)
                for (uint32_t b : order)
                    if (loop_of[a] != NONE && loop_of[a] == loop_of[b] && varying[a]) varying[b] = 1;
        }
    }

    // ---- order -------------------------------------------------------------
    bool ready(uint32_t n, uint32_t ignore_loop, Array<uint32_t>& inputs)
    {
        node_inputs(n, false, inputs);
        for (uint32_t k : inputs)
            if (live[k] && !done[k] && !(ignore_loop != NONE && loop_of[k] == ignore_loop)) return false;
        return true;
    }

    void schedule(const ages_deform_graph& g, Array<uint32_t>& order)
    {
        Array<uint32_t> inputs(host, AGES_MEM_TEMP);
        const uint32_t end = g.first_node + g.node_count;
        auto pending = [&](uint32_t n) {
            return d.nodes[n].kind == AGES_DEFORM_NODE_KERNEL && live[n] && !done[n];
        };
        order.clear();
        for (;;) {
            uint32_t pick = NONE;
            uint32_t left = NONE;
            for (uint32_t n = g.first_node; n < end && pick == NONE; ++n) {
                if (!pending(n)) continue;
                left = n;
                const uint32_t loop = loop_of[n];
                bool ok = true;
                // A loop starts only when everything outside it that it needs is done.
                for (uint32_t m = g.first_node; ok && m < end; ++m)
                    if (pending(m) && (m == n || (loop != NONE && loop_of[m] == loop))) ok = ready(m, loop, inputs);
                if (ok) pick = n;
            }
            if (pick == NONE) {
                if (left != NONE) error(AGES_DEFORM_DIAG_CYCLE, d.nodes[left].id, 0, "The graph has a cycle");
                return;
            }
            const uint32_t loop = loop_of[pick];
            if (loop == NONE) {
                done[pick] = 1;
                if (!order.push(pick)) out_of_memory = true;
                continue;
            }
            for (bool progress = true; progress;) {
                progress = false;
                for (uint32_t m = g.first_node; m < end; ++m) {
                    if (!pending(m) || loop_of[m] != loop || !ready(m, NONE, inputs)) continue;
                    done[m] = 1;
                    progress = true;
                    if (!order.push(m)) out_of_memory = true;
                }
            }
            for (uint32_t m = g.first_node; m < end; ++m) {
                if (pending(m) && loop_of[m] == loop) {
                    error(AGES_DEFORM_DIAG_CYCLE, d.nodes[m].id, 0, "The loop body has a cycle");
                    return;
                }
            }
        }
    }

    // ---- dispatches ---------------------------------------------------------
    bool consumer_is_live(uint32_t input) const
    {
        const uint32_t n = pin_node[input];
        const ages_deform_node& x = d.nodes[n];
        if (x.kind == AGES_DEFORM_NODE_KERNEL) return live[n] != 0;
        return true;
    }

    void note_access(const KernelSpec& spec, int32_t graph_type)
    {
        for (const KernelPin& pin : spec.pins)
            if (!pin.is_output && pin.source.kind == SRC_BUFFER && graph_type != AGES_DEFORM_GRAPH_SETUP)
                frame_reads[pin.source.index] = 1;
        for (const Sink& sink : spec.sinks)
            if (sink.kind == SINK_BUFFER && graph_type == AGES_DEFORM_GRAPH_SETUP) setup_writes[sink.buffer] = 1;
    }

    void finish_dispatch(const KernelSpec& spec, const ages_deform_graph& g, int32_t graph_type,
                         uint32_t domain_offset, uint32_t domain_length)
    {
        if (failed || out_of_memory) return;
        ProgramDispatch dispatch;
        memset(&dispatch, 0, sizeof dispatch);
        dispatch.graph_type = graph_type;
        dispatch.graph_name_id = g.name_id;
        if (domain_parse(str(domain_offset), domain_length, p.expr_ops, &dispatch.domain) != AGES_OK) {
            error(AGES_DEFORM_DIAG_EXPRESSION, spec.node_id, 0, "Bad execution domain");
            return;
        }
        const ages_result r = assemble_kernel(host, d, spec, p, dispatch, diags);
        if (r == AGES_DEFORM_ERR_GRAPH) failed = true;
        else if (r != AGES_OK) out_of_memory = true;
        else if (!p.dispatches.push(dispatch)) out_of_memory = true;
        note_access(spec, graph_type);
    }

    void emit_kernel(uint32_t n, uint32_t iteration, const ages_deform_graph& g)
    {
        const ages_deform_node& x = d.nodes[n];
        KernelSpec spec;
        spec.node_id = x.id;
        spec.source = str(x.source_offset);
        spec.source_length = x.source_length;
        spec.group_size = x.group_size_x ? x.group_size_x : 64u;
        spec.pins.init(host, AGES_MEM_TEMP);
        spec.sinks.init(host, AGES_MEM_TEMP);
        for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
            const ages_deform_pin& xp = d.pins[i];
            KernelPin pin;
            memset(&pin, 0, sizeof pin);
            pin.name = str(xp.name_offset);
            pin.name_length = xp.name_length;
            pin.type = xp.type;
            pin.id = xp.id;
            pin.is_output = xp.direction == AGES_DEFORM_PIN_OUTPUT ? 1u : 0u;
            pin.indexed = xp.domain_length ? 1u : 0u;
            if (!pin.is_output) {
                pin.source = resolve(pin_source[i], iteration, 0);
                if (pin.source.kind == SRC_NONE)
                    diagnose(diags, AGES_DEFORM_SEVERITY_WARNING, AGES_DEFORM_DIAG_UNCONNECTED, x.id, xp.id,
                             "Unconnected input reads 0");
            } else {
                pin.first_sink = spec.sinks.size();
                bool buffered = false;
                for (uint32_t l = 0; l < d.link_count; ++l) {
                    if (d.links[l].from_pin != i) continue;
                    const uint32_t to = d.links[l].to_pin;
                    if (!consumer_is_live(to)) continue;
                    const uint32_t tn = pin_node[to];
                    const ages_deform_node& t = d.nodes[tn];
                    Sink sink = {SINK_BUFFER, tn, to, 0, 0};
                    if (t.kind == AGES_DEFORM_NODE_INTERFACE) {
                        sink.kind = SINK_DI;
                        p.di_mask |= 1u << t.di;
                    } else if (t.kind == AGES_DEFORM_NODE_RESOURCE) {
                        sink.buffer = resource_buffer(t.ref_index);
                        sink.atomic = d.pins[to].flags;
                        if (sink.atomic && sink.buffer < p.buffers.size())
                            p.buffers[sink.buffer].flags |= AGES_DEFORM_BUFFER_ATOMIC;
                    } else {  // another kernel or a loop terminal reads it
                        if (buffered) continue;
                        buffered = true;
                        sink.buffer = output_buffer(i, iteration);
                    }
                    if (!spec.sinks.push(sink)) out_of_memory = true;
                }
                pin.sink_count = spec.sinks.size() - pin.first_sink;
            }
            if (!spec.pins.push(pin)) out_of_memory = true;
        }
        const int32_t type = g.type == AGES_DEFORM_GRAPH_UPDATE && !varying[n] ? AGES_DEFORM_GRAPH_SETUP : g.type;
        finish_dispatch(spec, g, type, x.domain_offset, x.domain_length);
    }

    // A written interface or resource whose value no kernel writes directly.
    void emit_copy(uint32_t input, const ages_deform_graph& g)
    {
        const uint32_t n = pin_node[input];
        const ages_deform_node& x = d.nodes[n];
        const ages_deform_pin& xp = d.pins[input];
        const uint32_t from = pin_source[input];
        KernelSpec spec;
        spec.node_id = x.id;
        const bool indexed = xp.domain_length != 0;
        spec.source = indexed ? kCopyIndexed : kCopySingle;
        spec.source_length = static_cast<uint32_t>(indexed ? sizeof(kCopyIndexed) - 1 : sizeof(kCopySingle) - 1);
        spec.group_size = 64;
        spec.pins.init(host, AGES_MEM_TEMP);
        spec.sinks.init(host, AGES_MEM_TEMP);

        KernelPin read;
        memset(&read, 0, sizeof read);
        read.name = kCopyRead;
        read.name_length = sizeof(kCopyRead) - 1;
        read.type = xp.type;
        read.indexed = indexed ? 1u : 0u;
        read.source = resolve(from, 0, 0);

        Sink sink = {SINK_DI, n, input, 0, 0};
        if (x.kind == AGES_DEFORM_NODE_RESOURCE) {
            sink.kind = SINK_BUFFER;
            sink.buffer = resource_buffer(x.ref_index);
            sink.atomic = xp.flags;
        } else {
            p.di_mask |= 1u << x.di;
        }
        KernelPin write = read;
        write.name = kCopyWrite;
        write.name_length = sizeof(kCopyWrite) - 1;
        write.is_output = 1;
        write.source = Source{SRC_NONE, 0, 0, 0};
        write.first_sink = 0;
        write.sink_count = 1;
        if (!spec.sinks.push(sink) || !spec.pins.push(read) || !spec.pins.push(write)) out_of_memory = true;
        finish_dispatch(spec, g, g.type, xp.domain_offset, xp.domain_length);
    }

    // `early`: copies that need no kernel result run before the graph's kernels.
    void emit_copies(const ages_deform_graph& g, bool early)
    {
        Array<uint32_t> from(host, AGES_MEM_TEMP);
        for (uint32_t n = g.first_node; n < g.first_node + g.node_count; ++n) {
            const ages_deform_node& x = d.nodes[n];
            const bool writable = x.kind == AGES_DEFORM_NODE_RESOURCE ||
                                  (x.kind == AGES_DEFORM_NODE_INTERFACE && x.di == AGES_DEFORM_DI_OUTPUT);
            if (!writable) continue;
            for (uint32_t i = x.first_pin; i < x.first_pin + x.pin_count; ++i) {
                const uint32_t source = pin_source[i];
                if (d.pins[i].direction != AGES_DEFORM_PIN_INPUT || source == NONE) continue;
                if (node_of(source).kind == AGES_DEFORM_NODE_KERNEL) continue;  // written directly
                from.clear();
                producers(source, true, 0, from);
                if (from.empty() == early) emit_copy(i, g);
            }
        }
    }

    void run()
    {
        if (!find_loops()) {
            out_of_memory = true;
            return;
        }
        if (failed) return;
        find_live();
        Array<uint32_t> order(host, AGES_MEM_TEMP);
        for (uint32_t gi = 0; gi < d.graph_count && !failed && !out_of_memory; ++gi) {
            const ages_deform_graph& g = d.graphs[gi];
            schedule(g, order);
            if (failed) return;
            find_varying(order);
            emit_copies(g, true);
            for (uint32_t k = 0; k < order.size() && !failed;) {
                const uint32_t loop = loop_of[order[k]];
                if (loop == NONE) {
                    emit_kernel(order[k], 0, g);
                    ++k;
                    continue;
                }
                uint32_t last = k;
                while (last < order.size() && loop_of[order[last]] == loop) ++last;
                const uint32_t count = d.nodes[d.nodes[loop].pair_node].loop_count;
                for (uint32_t it = 0; it < count; ++it)
                    for (uint32_t m = k; m < last; ++m) emit_kernel(order[m], it, g);
                k = last;
            }
            emit_copies(g, false);
        }
        for (uint32_t b = 0; b < p.buffers.size() && b < setup_writes.size(); ++b)
            if (setup_writes[b] && frame_reads[b]) p.buffers[b].flags |= AGES_DEFORM_BUFFER_PERSISTENT;
        if (!failed && !out_of_memory && p.dispatches.empty())
            error(AGES_DEFORM_DIAG_NO_OUTPUT, 0, 0, "Nothing writes the output or persistent data");
    }
};

}  // namespace
}  // namespace epic

ages_result compile_graph(Host host, const ages_deform_graph_desc& desc, Program& out,
                          Array<ages_deform_diagnostic>& diagnostics)
{
    const ages_result valid = validate_desc(host, desc, diagnostics);
    if (valid != AGES_OK) return valid;
    epic::Compiler c(host, desc, out, diagnostics);
    if (!c.init()) return AGES_ERR_OUT_OF_MEMORY;
    c.run();
    if (c.out_of_memory) return AGES_ERR_OUT_OF_MEMORY;
    return c.failed ? AGES_DEFORM_ERR_GRAPH : AGES_OK;
}

}  // namespace deform
}  // namespace ages

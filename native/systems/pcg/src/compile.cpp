// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Blob -> executable plan (DESIGN.md section 5.2): resolve pins against the node
// kinds, inline static subgraphs, remove reroutes and disabled nodes, order the
// nodes, check grids and required pins, and mark what can never run.
#include "ages/ages_pcg_nodes.h"
#include "src/internal.hpp"

namespace ages {
namespace pcg {
namespace {

// SWITCH options match ignoring ASCII case, as the original compares strings.
// compile.cpp (static choice) and the SWITCH node use the same rule.
bool same_text_ignoring_case(const char* a, const char* b) {
    for (;; ++a, ++b) {
        unsigned char x = static_cast<unsigned char>(*a), y = static_cast<unsigned char>(*b);
        if (x >= 'A' && x <= 'Z') x = static_cast<unsigned char>(x + 32);
        if (y >= 'A' && y <= 'Z') y = static_cast<unsigned char>(y + 32);
        if (x != y) return false;
        if (x == 0) return true;
    }
}

constexpr uint32_t kNone = AGES_PCG_NONE;
constexpr uint32_t kMaxDepth = 16;
constexpr uint32_t kMaxNodes = 1u << 18;
constexpr uint32_t kMaxEdges = 1u << 20;

bool valid_grid(uint32_t grid_m) { return grid_m >= 4 && grid_m <= 4194304 && !(grid_m & (grid_m - 1)); }

struct TPin {
    uint32_t label;
    uint32_t mask;
    uint32_t flags;
    uint32_t field;     // override pins: settings offset
    uint32_t blob_pin;  // in its blob, or kNone
};
struct TNode {
    uint32_t kind_id;
    const NodeKind* kind;
    uint32_t blob;
    uint32_t def;
    uint32_t report_node;
    uint64_t node_key;
    uint32_t flags;
    int32_t seed;
    uint32_t explicit_grid;  // GRID_SIZE
    uint32_t sets_grid;      // an enabled GRID_SIZE node
    uint32_t grid;           // rank from GRID_SIZE ancestors, 0 = the generator's grid
    uint32_t settings_at, settings_size;
    uint32_t in_first, in_count;
    uint32_t out_first, out_count;
    uint32_t ovr_first, ovr_count;
    uint32_t removed;
    uint32_t error;  // never runs
    uint32_t sub_in, sub_out;  // a subgraph's inlined INPUT and OUTPUT nodes
    uint64_t static_inactive;
};
struct TEdge {
    uint32_t from, from_pin;
    uint32_t to, to_pin;
    uint32_t to_override;
};

struct Compiler {
    ages_plugin_ctx* ctx;
    ages::Host host;
    CompiledGraph* g;
    ages::Array<ages_pcg_diag>* diags;
    ages::Array<TNode> nodes;
    ages::Array<TPin> pins;
    ages::Array<TEdge> edges;
    ages::Array<uint64_t> stack;  // subgraph asset ids being inlined
    ages::Array<CPin> result_pins;
    ages::Array<TEdge> result_edges;
    uint32_t input_node = kNone;  // blob 0's
    uint32_t output_node = kNone;
    bool oom = false;

    Compiler(ages_plugin_ctx* c, CompiledGraph* graph, ages::Array<ages_pcg_diag>* d)
        : ctx(c), host(c->host), g(graph), diags(d), nodes(host), pins(host), edges(host), stack(host),
          result_pins(host), result_edges(host)
    {
    }

    void diag(int32_t severity, int32_t code, uint32_t node, uint32_t pin, const char* fmt, ...) AGES_PRINTF_ATTR(6, 7)
    {
        ages_pcg_diag d = {};
        d.severity = severity;
        d.code = code;
        d.node_index = node;
        d.pin_index = pin;
        va_list args;
        va_start(args, fmt);
        __builtin_vsnprintf(d.message, sizeof d.message, fmt, args);
        va_end(args);
        if (diags->size() < 1024 && !diags->push(d)) oom = true;
    }
    template <class T>
    void push(ages::Array<T>& a, const T& v)
    {
        if (!a.push(v)) oom = true;
    }

    Strings strings_of(uint32_t blob) const
    {
        const BlobView v = blob_view(g->blobs[blob].data);
        Strings s;
        s.section = v.strings;
        s.section_size = v.h->strings_size;
        s.settings = v.settings;
        s.settings_size = v.h->settings_size;
        return s;
    }
    uint8_t* settings_of(const TNode& n) { return g->settings.data() + n.settings_at; }

    // ---- loading one blob ---------------------------------------------------------
    // Padded copy of the node's settings, defaults first.
    void copy_settings(TNode& n, const BlobView& v, const ages_pcg_node_def& def)
    {
        uint32_t size = 0;
        if (n.kind_id == AGES_PCG_NODE_SUBGRAPH) size = sizeof(ages_pcg_subgraph_settings);
        else if (n.kind) size = n.kind->settings_size;
        else if (n.kind_id == AGES_PCG_NODE_GRID_SIZE) size = sizeof(ages_pcg_grid_size_settings);
        const uint32_t at = (g->settings.size() + 7u) & ~7u;
        n.settings_at = at;
        n.settings_size = size;
        if (!g->settings.resize(at + size)) {
            oom = true;
            n.settings_size = 0;
            return;
        }
        if (!size) return;
        uint8_t* out = g->settings.data() + at;
        if (n.kind && n.kind->default_settings) memcpy(out, n.kind->default_settings, size);
        if (n.kind_id == AGES_PCG_NODE_GRID_SIZE) {
            const ages_pcg_grid_size_settings d = {256, 0};
            memcpy(out, &d, sizeof d);
        }
        const uint32_t take = def.settings_size < size ? def.settings_size : size;
        if (take) memcpy(out, v.settings + def.settings_offset, take);
    }

    // The node's pins in the order of its kind's pin table; blob pins that the
    // table does not name are matched by position (label 0), or are overrides.
    void resolve_pins(TNode& n, const BlobView& v, const ages_pcg_node_def& def, uint32_t* pin_map)
    {
        const ages_pcg_pin_def* bp = v.pins + def.pin_begin;
        PinSpec dynamic[256];
        const PinSpec* specs = nullptr;
        uint32_t spec_count = 0;
        if (n.kind && n.kind_id != AGES_PCG_NODE_SUBGRAPH) {
            specs = n.kind->pins;
            spec_count = n.kind->pin_count;
            if ((n.kind->flags & NODE_DYNAMIC_PINS) && n.kind->pins_for) {
                spec_count = n.kind->pins_for(settings_of(n), dynamic, 256);
                if (spec_count > 256) spec_count = 256;
                specs = dynamic;
            }
        }
        for (int32_t dir = AGES_PCG_PIN_IN; dir <= AGES_PCG_PIN_OUT; ++dir) {
            const uint32_t first = pins.size();
            if (specs) {
                for (uint32_t s = 0; s < spec_count; ++s) {
                    if (specs[s].direction != uint32_t(dir)) continue;
                    uint32_t found = kNone;
                    for (uint32_t i = 0; i < def.pin_count && found == kNone; ++i) {
                        if (bp[i].direction != dir || (bp[i].flags & AGES_PCG_PINF_OVERRIDE) ||
                            pin_map[def.pin_begin + i] != kNone)
                            continue;
                        if (specs[s].label == 0 || bp[i].label == specs[s].label) found = i;
                    }
                    TPin p = {specs[s].label, specs[s].data_mask, specs[s].flags, kNone, kNone};
                    if (found != kNone) {
                        p.label = bp[found].label;
                        p.mask = bp[found].data_mask & specs[s].data_mask ? bp[found].data_mask : specs[s].data_mask;
                        p.flags |= bp[found].flags;
                        p.blob_pin = def.pin_begin + found;
                        pin_map[def.pin_begin + found] = pins.size() - first;
                    }
                    push(pins, p);
                }
            } else {
                for (uint32_t i = 0; i < def.pin_count; ++i) {
                    if (bp[i].direction != dir || (bp[i].flags & AGES_PCG_PINF_OVERRIDE)) continue;
                    pin_map[def.pin_begin + i] = pins.size() - first;
                    push(pins, TPin{bp[i].label, bp[i].data_mask, bp[i].flags, kNone, def.pin_begin + i});
                }
            }
            if (dir == AGES_PCG_PIN_IN) {
                n.in_first = first;
                n.in_count = pins.size() - first;
            } else {
                n.out_first = first;
                n.out_count = pins.size() - first;
            }
        }
        n.ovr_first = pins.size();
        for (uint32_t i = 0; i < def.pin_count; ++i) {
            if (bp[i].direction != AGES_PCG_PIN_IN || !(bp[i].flags & AGES_PCG_PINF_OVERRIDE)) continue;
            if (bp[i].override_field >= n.settings_size) {
                diag(AGES_LOG_WARN, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone,
                     "override pin points outside the settings");
                continue;
            }
            pin_map[def.pin_begin + i] = pins.size() - n.ovr_first;
            push(pins, TPin{bp[i].label, bp[i].data_mask, bp[i].flags, bp[i].override_field, def.pin_begin + i});
        }
        n.ovr_count = pins.size() - n.ovr_first;
        for (uint32_t i = 0; i < def.pin_count; ++i) {
            if (n.kind && pin_map[def.pin_begin + i] == kNone && !(bp[i].flags & AGES_PCG_PINF_OVERRIDE))
                diag(AGES_LOG_WARN, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone, "pin %u is not a pin of %s", i,
                     n.kind->name);
        }
    }

    // Add every node and edge of a blob. report_node is the subgraph node of blob 0
    // being inlined, or kNone for blob 0 itself.
    void add_blob(uint32_t blob, uint32_t report_node, uint64_t key_seed, uint32_t depth)
    {
        const BlobView v = blob_view(g->blobs[blob].data);
        const uint32_t base = nodes.size();
        if (v.h->node_count > kMaxNodes - base || v.h->edge_count > kMaxEdges - edges.size()) {
            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_BLOB, report_node, kNone, "graph too large after inlining");
            return;
        }
        ages::Array<uint32_t> pin_map(host);
        if (!pin_map.resize(v.h->pin_count)) {
            oom = true;
            return;
        }
        for (uint32_t& m : pin_map) m = kNone;

        for (uint32_t i = 0; i < v.h->node_count && !oom; ++i) {
            const ages_pcg_node_def& def = v.nodes[i];
            TNode n = {};
            n.kind_id = def.kind;
            // Subgraphs are the runtime's own: no registered kind runs them.
            n.kind = def.kind == AGES_PCG_NODE_SUBGRAPH ? nullptr : ctx->nodes.find(int32_t(def.kind));
            n.blob = blob;
            n.def = i;
            n.report_node = report_node == kNone ? i : report_node;
            Hasher h;
            h.u64(key_seed);
            h.u32(i);
            n.node_key = report_node == kNone ? i : h.value();
            n.flags = def.flags;
            n.seed = def.seed;
            n.sub_in = n.sub_out = kNone;
            copy_settings(n, v, def);
            if (oom) return;
            resolve_pins(n, v, def, pin_map.data());
            // A grid stored on the node itself acts as a GRID_SIZE node in front
            // of it (a GRID_SIZE node's settings take precedence).
            if (def.grid_m && def.kind != AGES_PCG_NODE_GRID_SIZE && !(def.flags & AGES_PCG_NODEF_DISABLED)) {
                if (valid_grid(def.grid_m)) {
                    n.explicit_grid = def.grid_m;
                    n.sets_grid = 1;
                } else {
                    diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone,
                         "grid size %u is not a power of two in 4..4194304", def.grid_m);
                }
            }

            const bool structural = def.kind == AGES_PCG_NODE_REROUTE || def.kind == AGES_PCG_NODE_GRID_SIZE ||
                                    def.kind == AGES_PCG_NODE_SUBGRAPH || def.kind == AGES_PCG_NODE_OUTPUT;
            if (def.kind == AGES_PCG_NODE_GRID_SIZE) {
                ages_pcg_grid_size_settings s;
                memcpy(&s, settings_of(n), sizeof s);
                n.explicit_grid = s.grid_m;
                n.sets_grid = (def.flags & AGES_PCG_NODEF_DISABLED) ? 0u : 1u;
                if (s.grid_m != AGES_PCG_GRID_UNBOUNDED && !valid_grid(s.grid_m)) {
                    diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone,
                         "grid size %u is not a power of two in 4..4194304", s.grid_m);
                    n.sets_grid = 0;
                }
            }
            if (!n.kind && !structural) {
                diag(AGES_LOG_ERROR, AGES_PCG_DIAG_UNKNOWN_NODE_KIND, n.report_node, kNone, "unknown node kind %u",
                     def.kind);
                n.error = 1;
            }
            if (n.kind && !structural && !(def.flags & AGES_PCG_NODEF_DISABLED)) {
                if (def.kind_version == 0) {
                    diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone, "%s: settings version 0",
                         n.kind->name);
                    n.error = 1;
                } else if (n.kind->validate) {
                    DiagSink sink;
                    sink.list.init(host);
                    sink.node_index = n.report_node;
                    const bool ok = n.kind->validate(settings_of(n), strings_of(blob), sink);
                    for (const ages_pcg_diag& d : sink.list) push(*diags, d);
                    if (!ok || sink.errors) {
                        if (!sink.errors)
                            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, n.report_node, kNone,
                                 "%s: invalid settings", n.kind->name);
                        n.error = 1;
                    }
                }
            }
            push(nodes, n);
        }
        if (oom) return;

        for (uint32_t i = 0; i < v.h->edge_count; ++i) {
            const ages_pcg_edge_def& e = v.edges[i];
            const ages_pcg_pin_def& from = v.pins[e.from_pin];
            const ages_pcg_pin_def& to = v.pins[e.to_pin];
            const uint32_t from_index = pin_map[e.from_pin];
            const uint32_t to_index = pin_map[e.to_pin];
            if (from_index == kNone || to_index == kNone || (from.flags & AGES_PCG_PINF_OVERRIDE)) continue;
            const TNode& dst = nodes[base + to.node];
            const uint32_t ovr = (to.flags & AGES_PCG_PINF_OVERRIDE) ? 1u : 0u;
            const TPin& dp = pins[(ovr ? dst.ovr_first : dst.in_first) + to_index];
            const TNode& src = nodes[base + from.node];
            const TPin& sp = pins[src.out_first + from_index];
            const bool dataless = (dp.flags | sp.flags) & AGES_PCG_PINF_DATALESS;
            if (!dataless && !(dp.mask & sp.mask)) {
                diag(AGES_LOG_ERROR, AGES_PCG_DIAG_TYPE_MISMATCH, dst.report_node, to_index,
                     "incompatible data: output mask 0x%x, input mask 0x%x", sp.mask, dp.mask);
                continue;
            }
            push(edges, TEdge{base + from.node, from_index, base + to.node, to_index, ovr});
        }

        const uint32_t end = nodes.size();
        for (uint32_t i = base; i < end && !oom; ++i) {
            if (nodes[i].kind_id != AGES_PCG_NODE_SUBGRAPH || (nodes[i].flags & AGES_PCG_NODEF_DISABLED)) continue;
            inline_subgraph(i, depth);
        }
    }

    // ---- subgraphs ------------------------------------------------------------------
    void inline_subgraph(uint32_t s, uint32_t depth)
    {
        ages_pcg_subgraph_settings settings;
        memcpy(&settings, settings_of(nodes[s]), sizeof settings);
        const uint32_t report = nodes[s].report_node;
        if (settings.flags & AGES_PCG_SUBGRAPH_DYNAMIC) {
            // Resolved when the node runs; listed so that a change to the asset
            // is noticed.
            bool listed = false;
            for (uint64_t id : g->subgraphs) listed = listed || id == settings.graph_asset_id;
            if (!listed) push(g->subgraphs, settings.graph_asset_id);
            return;
        }
        bool listed = false;
        for (uint64_t id : g->subgraphs) listed = listed || id == settings.graph_asset_id;
        if (!listed) push(g->subgraphs, settings.graph_asset_id);

        for (uint64_t id : stack) {
            if (id != settings.graph_asset_id) continue;
            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_CYCLE, report, kNone, "subgraph contains itself");
            nodes[s].error = 1;
            return;
        }
        const Asset* child = find_asset(ctx, settings.graph_asset_id);
        if (!child) {
            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_MISSING_SUBGRAPH, report, kNone, "subgraph asset %llu is not registered",
                 static_cast<unsigned long long>(settings.graph_asset_id));
            nodes[s].error = 1;
            return;
        }
        if (depth >= kMaxDepth) {
            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_CYCLE, report, kNone, "subgraphs nested too deeply");
            nodes[s].error = 1;
            return;
        }
        BlobCopy copy = {static_cast<uint8_t*>(host.alloc_bytes(child->blob.size, 8, AGES_MEM_ASSET)), child->blob.size};
        if (!copy.data || !g->blobs.push(copy)) {
            if (copy.data) host.free(copy.data);
            oom = true;
            return;
        }
        memcpy(copy.data, child->blob.data, size_t(copy.size));
        const BlobView v = blob_view(copy.data);
        const uint32_t base = nodes.size();
        push(stack, settings.graph_asset_id);
        add_blob(g->blobs.size() - 1, report, nodes[s].node_key, depth + 1);
        stack.pop();
        if (oom || nodes.size() < base + v.h->node_count) return;
        nodes[s].sub_in = base + v.h->input_node;
        nodes[s].sub_out = base + v.h->output_node;
    }

    // Edges into (node, pin), in order.
    void sources_of(uint32_t node, uint32_t pin, ages::Array<TEdge>& out) const
    {
        out.clear();
        for (const TEdge& e : edges)
            if (e.to == node && e.to_pin == pin && !e.to_override) out.push(e);
    }
    // Replace every edge leaving (node, pin) by one edge per source, in place.
    void rewire(uint32_t node, uint32_t pin, const ages::Array<TEdge>& sources)
    {
        ages::Array<TEdge> next(host);
        for (const TEdge& e : edges) {
            if (e.from != node || e.from_pin != pin) {
                push(next, e);
                continue;
            }
            for (const TEdge& s : sources) push(next, TEdge{s.from, s.from_pin, e.to, e.to_pin, e.to_override});
        }
        if (next.size() > kMaxEdges) oom = true;
        edges.swap(next);
    }
    void remove_edges_into(uint32_t node)
    {
        uint32_t w = 0;
        for (uint32_t r = 0; r < edges.size(); ++r)
            if (edges[r].to != node) edges[w++] = edges[r];
        edges.resize(w);
    }
    uint32_t match_pin(uint32_t first, uint32_t count, uint32_t label, uint32_t position) const
    {
        for (uint32_t i = 0; i < count; ++i)
            if (pins[first + i].label == label) return i;
        return position < count ? position : kNone;
    }
    void splice_subgraph(uint32_t s)
    {
        const TNode sub = nodes[s];
        const TNode ci = nodes[sub.sub_in];
        const TNode co = nodes[sub.sub_out];
        ages::Array<TEdge> sources(host);
        // The child's INPUT keeps providing the cell volume on pins the parent
        // leaves unconnected.
        for (uint32_t j = 0; j < sub.in_count; ++j) {
            sources_of(s, j, sources);
            const uint32_t k = match_pin(ci.out_first, ci.out_count, pins[sub.in_first + j].label, j);
            if (k != kNone && sources.size()) rewire(sub.sub_in, k, sources);
        }
        for (uint32_t j = 0; j < sub.out_count; ++j) {
            const uint32_t k = match_pin(co.in_first, co.in_count, pins[sub.out_first + j].label, j);
            sources.clear();
            if (k != kNone) sources_of(sub.sub_out, k, sources);
            rewire(s, j, sources);
        }
        remove_edges_into(s);
        remove_edges_into(sub.sub_out);
        nodes[s].removed = 1;
        nodes[sub.sub_out].removed = 1;
    }
    // Reroutes, grid sizes and disabled nodes: their first input stands in for
    // their first output.
    void splice_passthrough(uint32_t n)
    {
        ages::Array<TEdge> sources(host);
        if (n == output_node) keep_results(n);
        if (nodes[n].in_count) sources_of(n, 0, sources);
        for (uint32_t j = 0; j < nodes[n].out_count; ++j) {
            if (j == 0) rewire(n, 0, sources);
            else {
                ages::Array<TEdge> none(host);
                rewire(n, j, none);
            }
        }
        remove_edges_into(n);
        nodes[n].removed = 1;
    }

    // What blob 0's OUTPUT reads, kept before the node is spliced away.
    void keep_results(uint32_t n)
    {
        ages::Array<TEdge> sources(host);
        for (uint32_t j = 0; j < nodes[n].in_count; ++j) {
            const TPin& p = pins[nodes[n].in_first + j];
            sources_of(n, j, sources);
            push(result_pins, CPin{p.label, p.mask, p.flags, result_edges.size(), sources.size()});
            for (const TEdge& e : sources) push(result_edges, e);
        }
    }

    // ---- ordering ------------------------------------------------------------------
    // Kahn, smallest index first. Nodes left out sit on or behind a cycle.
    void kahn(ages::Array<uint32_t>& order, ages::Array<uint8_t>& done)
    {
        const uint32_t n = nodes.size();
        ages::Array<uint32_t> degree(host), heap(host), first(host), list(host);
        if (!degree.resize(n) || !done.resize(n) || !first.resize(n + 1) || !list.resize(edges.size())) {
            oom = true;
            return;
        }
        for (const TEdge& e : edges) {
            ++degree[e.to];
            ++first[e.from + 1];
        }
        for (uint32_t i = 0; i < n; ++i) first[i + 1] += first[i];
        ages::Array<uint32_t> fill(host);
        if (!fill.append(first.data(), n)) {
            oom = true;
            return;
        }
        for (const TEdge& e : edges) list[fill[e.from]++] = e.to;

        const auto heap_push = [&](uint32_t v) {
            if (!heap.push(v)) {
                oom = true;
                return;
            }
            for (uint32_t i = heap.size() - 1; i && heap[(i - 1) / 2] > heap[i]; i = (i - 1) / 2) {
                const uint32_t t = heap[i];
                heap[i] = heap[(i - 1) / 2];
                heap[(i - 1) / 2] = t;
            }
        };
        const auto heap_pop = [&]() {
            const uint32_t top = heap[0];
            heap[0] = heap.back();
            heap.pop();
            for (uint32_t i = 0;;) {
                uint32_t m = i;
                for (uint32_t c = 2 * i + 1; c <= 2 * i + 2 && c < heap.size(); ++c)
                    if (heap[c] < heap[m]) m = c;
                if (m == i) break;
                const uint32_t t = heap[i];
                heap[i] = heap[m];
                heap[m] = t;
                i = m;
            }
            return top;
        };
        order.clear();
        for (uint32_t i = 0; i < n; ++i)
            if (!degree[i]) heap_push(i);
        while (heap.size() && !oom) {
            const uint32_t v = heap_pop();
            push(order, v);
            done[v] = 1;
            for (uint32_t k = first[v]; k < first[v + 1]; ++k)
                if (--degree[list[k]] == 0) heap_push(list[k]);
        }
    }
    bool reaches_itself(uint32_t start, const ages::Array<uint8_t>& done)
    {
        ages::Array<uint32_t> todo(host);
        ages::Array<uint8_t> seen(host);
        if (!seen.resize(nodes.size())) {
            oom = true;
            return false;
        }
        push(todo, start);
        while (todo.size() && !oom) {
            const uint32_t v = todo.back();
            todo.pop();
            for (const TEdge& e : edges) {
                if (e.from != v || done[e.to]) continue;
                if (e.to == start) return true;
                if (!seen[e.to]) {
                    seen[e.to] = 1;
                    push(todo, e.to);
                }
            }
        }
        return false;
    }
    void order_nodes(ages::Array<uint32_t>& order)
    {
        ages::Array<uint8_t> done(host);
        kahn(order, done);
        if (oom || order.size() == nodes.size()) return;
        ages::Array<uint32_t> cyclic(host);
        uint32_t tested = 0;
        for (uint32_t i = 0; i < nodes.size(); ++i) {
            if (done[i] || ++tested > 4096 || !reaches_itself(i, done)) continue;
            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_CYCLE, nodes[i].report_node, kNone, "node is part of a cycle");
            push(cyclic, i);
        }
        // Cut the cycles so everything gets a place; the cut nodes never run.
        for (uint32_t i : cyclic) {
            nodes[i].error = 1;
            remove_edges_into(i);
        }
        if (cyclic.empty()) {  // too many nodes to test: cut all that is left
            for (uint32_t i = 0; i < nodes.size(); ++i) {
                if (done[i]) continue;
                nodes[i].error = 1;
                remove_edges_into(i);
            }
        }
        kahn(order, done);
        if (order.size() != nodes.size()) {
            for (uint32_t i = 0; i < nodes.size(); ++i) {
                if (done[i]) continue;
                nodes[i].error = 1;
                remove_edges_into(i);
            }
            kahn(order, done);
        }
    }

    // Each node gets the grid of its GRID_SIZE ancestors (the finest of them). A
    // node may only read from a coarser grid or its own; the order is checked
    // against the graph's default grid (a generator with another default clamps).
    void check_grids(const ages::Array<uint32_t>& order)
    {
        const uint32_t base = grid_rank(g->default_grid_m);
        ages::Array<uint32_t> level(host);  // with the graph's default grid
        if (!level.resize(nodes.size())) {
            oom = true;
            return;
        }
        for (uint32_t n : order) {
            uint32_t own = 0, finest = kGridCoarsest;
            for (const TEdge& e : edges) {
                if (e.to != n) continue;
                const uint32_t src = nodes[e.from].grid;
                if (src && (!own || src < own)) own = src;
                if (level[e.from] < finest) finest = level[e.from];
            }
            TNode& node = nodes[n];
            if (node.sets_grid) {
                own = grid_rank(node.explicit_grid);
                if (finest < own)
                    diag(AGES_LOG_ERROR, AGES_PCG_DIAG_GRID_ORDER, node.report_node, 0,
                         "reads from a %u m grid, finer than its own %u m grid", rank_grid(finest), node.explicit_grid);
            }
            node.grid = own;
            const uint32_t mine = own ? own : base;
            level[n] = finest < mine ? finest : mine;
        }
    }

    // Grid levels of the emitted plan, with the graph's default grid.
    void count_grids()
    {
        for (const CNode& c : g->nodes) g->multi_grid |= c.grid ? 1u : 0u;
        if (!g->multi_grid) return;
        ages::Array<uint32_t> ranks(host);
        if (!node_ranks(g, grid_rank(g->default_grid_m), &ranks)) {
            oom = true;
            return;
        }
        uint32_t seen[AGES_PCG_MAX_GRID_LEVELS];
        uint32_t count = 0;
        for (uint32_t i = 0; i < g->nodes.size(); ++i) {
            if (!node_runs(g->nodes[i])) continue;
            bool have = false;
            for (uint32_t k = 0; k < count; ++k) have = have || seen[k] == ranks[i];
            if (have) continue;
            if (count == AGES_PCG_MAX_GRID_LEVELS) {
                diag(AGES_LOG_ERROR, AGES_PCG_DIAG_BAD_SETTINGS, g->nodes[i].report_node, kNone,
                     "more than %u grid sizes: grid size nodes are ignored", AGES_PCG_MAX_GRID_LEVELS);
                for (CNode& c : g->nodes) c.grid = 0;
                g->multi_grid = 0;
                g->grid_count = 1;
                return;
            }
            seen[count++] = ranks[i];
        }
        g->grid_count = count ? count : 1;
    }

    // ---- culling --------------------------------------------------------------------
    // Output pins a constant branch or switch never uses.
    void static_choice(TNode& n)
    {
        if (!n.kind || n.error) return;
        if (n.kind_id != AGES_PCG_NODE_BRANCH && n.kind_id != AGES_PCG_NODE_SWITCH) return;
        for (uint32_t i = 0; i < n.ovr_count; ++i) {
            for (const TEdge& e : edges)
                if (e.to_override && e.to_pin == i && &nodes[e.to] == &n) return;
        }
        uint32_t active = kNone;
        if (n.kind_id == AGES_PCG_NODE_BRANCH) {
            if (n.settings_size < sizeof(ages_pcg_branch_settings)) return;
            ages_pcg_branch_settings s;
            memcpy(&s, settings_of(n), sizeof s);
            const uint32_t label = ages_name_id(s.output_to_b ? AGES_PCG_LABEL_OUTPUT_B : AGES_PCG_LABEL_OUTPUT_A);
            active = match_pin(n.out_first, n.out_count, label, s.output_to_b ? 1u : 0u);
        } else {
            if (n.settings_size < sizeof(ages_pcg_switch_settings)) return;
            ages_pcg_switch_settings s;
            memcpy(&s, settings_of(n), sizeof s);
            const Strings strings = strings_of(n.blob);
            const void* options = strings.data(s.options_offset, uint64_t(s.option_count) * 4, 4);
            if (!options || n.out_count != s.option_count + 1) return;
            active = s.option_count;  // Default
            for (uint32_t i = 0; i < s.option_count; ++i) {
                uint32_t value;
                memcpy(&value, static_cast<const uint8_t*>(options) + 4 * i, 4);
                bool match;
                if (s.selection_mode == AGES_PCG_SWITCH_STRING) {
                    const char* a = strings.at(value);
                    const char* b = strings.at(s.string_selection);
                    match = a && b && same_text_ignoring_case(a, b);
                } else {
                    match = int32_t(value) == s.integer_selection;
                }
                if (match) {
                    active = i;
                    break;
                }
            }
        }
        if (active == kNone) return;
        for (uint32_t i = 0; i < n.out_count && i < 64; ++i)
            if (i != active) n.static_inactive |= 1ull << i;
    }

    void emit_results(const ages::Array<uint32_t>& index)
    {
        for (const CPin& pin : result_pins) {
            CPin out = pin;
            out.first_edge = g->edges.size();
            for (uint32_t k = pin.first_edge; k < pin.first_edge + pin.edge_count; ++k) {
                const TEdge& e = result_edges[k];
                if (index[e.from] != kNone) push(g->edges, CInput{index[e.from], e.from_pin});
            }
            out.edge_count = g->edges.size() - out.first_edge;
            push(g->results, out);
        }
    }

    // ---- emit -------------------------------------------------------------------------
    void emit(const ages::Array<uint32_t>& order)
    {
        ages::Array<uint32_t> index(host);
        if (!index.resize(nodes.size())) {
            oom = true;
            return;
        }
        for (uint32_t& i : index) i = kNone;
        // Edges grouped by target, keeping their order.
        ages::Array<uint32_t> first(host), grouped(host);
        if (!first.resize(nodes.size() + 1) || !grouped.resize(edges.size())) {
            oom = true;
            return;
        }
        for (const TEdge& e : edges) ++first[e.to + 1];
        for (uint32_t i = 0; i < nodes.size(); ++i) first[i + 1] += first[i];
        {
            ages::Array<uint32_t> fill(host);
            if (!fill.append(first.data(), nodes.size())) {
                oom = true;
                return;
            }
            for (uint32_t k = 0; k < edges.size(); ++k) grouped[fill[edges[k].to]++] = k;
        }

        for (uint32_t t : order) {
            TNode& n = nodes[t];
            if (n.removed || oom) continue;
            static_choice(n);

            CNode c = {};
            c.kind = n.kind;
            c.kind_id = n.kind_id;
            c.report_node = n.report_node;
            c.node_key = n.node_key;
            c.blob = n.blob;
            c.settings_at = n.settings_at;
            c.settings_size = n.settings_size;
            c.seed = n.seed;
            c.flags = n.flags;
            c.out_count = n.out_count;
            c.grid = n.grid;
            if (n.kind_id == AGES_PCG_NODE_SUBGRAPH) {
                c.out_label_first = g->labels.size();
                for (uint32_t j = 0; j < n.out_count; ++j) push(g->labels, pins[n.out_first + j].label);
            }
            c.static_inactive = n.static_inactive;
            c.culled = n.error;

            uint32_t connected = 0, live = 0;
            c.in_first = g->pins.size();
            c.in_count = n.in_count;
            for (uint32_t pass = 0; pass < 2; ++pass) {
                const uint32_t count = pass ? n.ovr_count : n.in_count;
                if (pass) {
                    c.override_first = g->overrides.size();
                    c.override_count = n.ovr_count;
                }
                for (uint32_t j = 0; j < count; ++j) {
                    const uint32_t begin = g->edges.size();
                    uint32_t pin_live = 0;
                    for (uint32_t k = first[t]; k < first[t + 1]; ++k) {
                        const TEdge& e = edges[grouped[k]];
                        if (e.to_override != pass || e.to_pin != j || index[e.from] == kNone) continue;
                        const CNode& src = g->nodes[index[e.from]];
                        push(g->edges, CInput{index[e.from], e.from_pin});
                        ++connected;
                        if (!src.culled && !(e.from_pin < 64 && (src.static_inactive >> e.from_pin & 1))) ++pin_live;
                    }
                    live += pin_live;
                    const uint32_t edge_count = g->edges.size() - begin;
                    if (pass) {
                        push(g->overrides, COverride{pins[n.ovr_first + j].field, begin, edge_count});
                        continue;
                    }
                    const TPin& p = pins[n.in_first + j];
                    push(g->pins, CPin{p.label, p.mask, p.flags, begin, edge_count});
                    if (p.flags & AGES_PCG_PINF_REQUIRED) {
                        if (!edge_count && !c.culled) {
                            diag(AGES_LOG_ERROR, AGES_PCG_DIAG_MISSING_INPUT, n.report_node, j,
                                 "%s: required input is not connected", n.kind ? n.kind->name : "node");
                            c.culled = 1;
                        } else if (edge_count && !pin_live) {
                            c.culled = 1;
                        }
                    }
                }
            }
            if (connected && !live) c.culled = 1;
            if (c.culled) c.static_inactive = ~0ull;
            else ++g->task_count;
            index[t] = g->nodes.size();
            push(g->nodes, c);
            if (t == input_node) {
                g->input_node = index[t];
                g->input_label_first = g->labels.size();
                g->input_label_count = n.out_count;
                for (uint32_t j = 0; j < n.out_count; ++j) push(g->labels, pins[n.out_first + j].label);
            }

            if (c.culled || !c.kind) continue;
            if (c.kind->influence) {
                const float m = c.kind->influence(g->settings.data() + c.settings_at, *host.api()->space);
                if (m > g->margin && __builtin_isfinite(m)) g->margin = m;
            }
            if (c.kind_id == AGES_PCG_NODE_GET_SOURCES && c.settings_size >= sizeof(ages_pcg_get_sources_settings)) {
                ages_pcg_get_sources_settings s;
                memcpy(&s, g->settings.data() + c.settings_at, sizeof s);
                SourceFilter f = {};
                // Overridden filters are unknown here: match everything.
                f.kind_mask = c.override_count ? AGES_PCG_DATA_ANY : s.kind_mask;
                f.tag_mode = c.override_count ? AGES_PCG_TAGS_NONE : s.tag_mode;
                f.tag_count = s.tag_count < AGES_PCG_MAX_SOURCE_TAGS ? s.tag_count : AGES_PCG_MAX_SOURCE_TAGS;
                memcpy(f.tags, s.tags, f.tag_count * sizeof(uint32_t));
                push(g->filters, f);
            }
        }
        if (!oom) emit_results(index);
    }

    void run(const BlobCopy& blob, uint64_t asset_id)
    {
        BlobCopy copy = {static_cast<uint8_t*>(host.alloc_bytes(blob.size, 8, AGES_MEM_ASSET)), blob.size};
        if (!copy.data || !g->blobs.push(copy)) {
            if (copy.data) host.free(copy.data);
            oom = true;
            return;
        }
        memcpy(copy.data, blob.data, size_t(blob.size));
        const BlobView v = blob_view(copy.data);
        g->node_count = v.h->node_count;
        g->default_grid_m = v.h->default_grid_m;
        if (v.h->radius_count && !g->radii.append(v.radii, v.h->radius_count)) oom = true;
        push(stack, asset_id);
        input_node = v.h->input_node;
        output_node = v.h->output_node;
        add_blob(0, kNone, asset_id, 0);
        if (oom) return;

        // Subgraphs, innermost first (they were added after their parents).
        for (uint32_t i = nodes.size(); i-- > 0 && !oom;) {
            if (nodes[i].kind_id != AGES_PCG_NODE_SUBGRAPH || (nodes[i].flags & AGES_PCG_NODEF_DISABLED)) continue;
            if (nodes[i].sub_in != kNone) splice_subgraph(i);
        }
        ages::Array<uint32_t> order(host);
        order_nodes(order);
        if (oom) return;
        check_grids(order);
        for (uint32_t t : order) {
            const TNode& n = nodes[t];
            if (n.removed) continue;
            if (n.kind_id == AGES_PCG_NODE_REROUTE || n.kind_id == AGES_PCG_NODE_GRID_SIZE ||
                n.kind_id == AGES_PCG_NODE_OUTPUT || (n.flags & AGES_PCG_NODEF_DISABLED))
                splice_passthrough(t);
        }
        // A subgraph that could not be inlined stays as a culled node.
        emit(order);
        if (!oom) count_grids();

        Hasher h;
        for (const BlobCopy& b : g->blobs) h.bytes(b.data, b.size);
        g->content_crc = h.value();
    }
};

}  // namespace

CompiledGraph* compile_graph(ages_plugin_ctx* ctx, uint64_t asset_id, const BlobCopy& blob,
                             ages::Array<ages_pcg_diag>* diags)
{
    CompiledGraph* g = ctx->host.create<CompiledGraph>(ctx->host);
    if (!g) return nullptr;
    diags->clear();
    Compiler c(ctx, g, diags);
    c.run(blob, asset_id);
    if (c.oom) {
        graph_release(g);
        return nullptr;
    }
    return g;
}

}  // namespace pcg
}  // namespace ages

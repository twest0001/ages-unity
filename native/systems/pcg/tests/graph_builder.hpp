// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds cooked graph blobs (ages_pcg_graph.h) in code, for tests. Header only;
// uses the C++ standard library (test executables only).
//
//   GraphBuilder g;                           // starts with INPUT and OUTPUT
//   uint32_t n = g.node(my_kind, &settings, sizeof settings, flags, seed);
//   g.pins(n, kind_table, count);             // or g.in()/g.out()
//   g.edge(g.input(), "In", n, "In");
//   std::vector<uint8_t> blob = g.build();
#ifndef AGES_PCG_GRAPH_BUILDER_HPP
#define AGES_PCG_GRAPH_BUILDER_HPP

#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

#include "ages/ages_pcg_graph.h"
#include "ages/ages_pcg_nodes.h"
#include "src/iface/pcg_node.hpp"

class GraphBuilder {
public:
    std::vector<ages_pcg_node_def> nodes;
    std::vector<ages_pcg_pin_def> pin_defs;  // unsorted; build() groups them by node
    std::vector<ages_pcg_edge_def> edges;    // indices into pin_defs
    std::vector<ages_pcg_param_def> params;
    std::vector<ages_pcg_grid_radius> radii;
    std::vector<uint8_t> settings;
    std::string strings;
    uint32_t default_grid_m = 0;
    uint32_t flags = 0;

    explicit GraphBuilder(bool with_io = true)
    {
        strings.push_back(0);  // offset 0 is the empty string
        if (with_io) {
            input_ = node(AGES_PCG_NODE_INPUT, nullptr, 0);
            out(input_, AGES_PCG_LABEL_IN, AGES_PCG_DATA_VOLUME);  // the contract names it "In"
            output_ = node(AGES_PCG_NODE_OUTPUT, nullptr, 0);
            in(output_, AGES_PCG_LABEL_IN, AGES_PCG_DATA_ANY);
        }
    }
    uint32_t input() const { return input_; }
    uint32_t output() const { return output_; }
    void set_io(uint32_t in_node, uint32_t out_node)
    {
        input_ = in_node;
        output_ = out_node;
    }

    // Offset in the string section. Equal strings share one copy.
    uint32_t string(const char* s)
    {
        const std::string key(s ? s : "");
        size_t at = 0;
        while (at < strings.size()) {
            const size_t len = strlen(strings.c_str() + at);
            if (key == strings.c_str() + at) return uint32_t(at);
            at += len + 1;
        }
        const uint32_t offset = uint32_t(strings.size());
        strings += key;
        strings.push_back(0);
        return offset;
    }
    // Append bytes to the settings section (8-aligned); for arrays that settings
    // refer to by offset. Returns the offset.
    uint64_t data(const void* bytes, uint64_t size)
    {
        while (settings.size() & 7u) settings.push_back(0);
        const uint64_t offset = settings.size();
        const uint8_t* p = static_cast<const uint8_t*>(bytes);
        if (size) settings.insert(settings.end(), p, p + size);
        return offset;
    }
    uint32_t node(uint32_t kind, const void* node_settings, uint32_t size, uint32_t node_flags = 0, int32_t seed = 0,
                  uint32_t version = 1)
    {
        ages_pcg_node_def n = {};
        n.uid[0] = uint32_t(nodes.size() + 1);
        n.kind = kind;
        n.kind_version = version;
        n.settings_offset = data(node_settings, size);
        n.settings_size = size;
        n.flags = node_flags;
        n.seed = seed;
        n.title = AGES_PCG_NONE;
        nodes.push_back(n);
        return uint32_t(nodes.size() - 1);
    }
    uint32_t in(uint32_t n, const char* label, uint32_t mask, uint32_t pin_flags = 0,
                uint32_t override_field = AGES_PCG_NONE)
    {
        return pin(n, ages_name_id(label), AGES_PCG_PIN_IN, mask, pin_flags, override_field);
    }
    uint32_t out(uint32_t n, const char* label, uint32_t mask, uint32_t pin_flags = 0)
    {
        return pin(n, ages_name_id(label), AGES_PCG_PIN_OUT, mask, pin_flags, AGES_PCG_NONE);
    }
    uint32_t pin(uint32_t n, uint32_t label, int32_t direction, uint32_t mask, uint32_t pin_flags,
                 uint32_t override_field)
    {
        ages_pcg_pin_def p = {};
        p.node = n;
        p.label = label;
        p.direction = direction;
        p.data_mask = mask;
        p.flags = pin_flags;
        p.override_field = override_field;
        pin_defs.push_back(p);
        return uint32_t(pin_defs.size() - 1);
    }
    // All pins of a kind's pin table.
    void pins(uint32_t n, const ages::pcg::PinSpec* table, uint32_t count)
    {
        for (uint32_t i = 0; i < count; ++i)
            pin(n, table[i].label, int32_t(table[i].direction), table[i].data_mask, table[i].flags, AGES_PCG_NONE);
    }
    uint32_t find_pin(uint32_t n, uint32_t label, int32_t direction) const
    {
        for (uint32_t i = 0; i < pin_defs.size(); ++i)
            if (pin_defs[i].node == n && pin_defs[i].label == label && pin_defs[i].direction == direction) return i;
        return AGES_PCG_NONE;
    }
    void edge(uint32_t from, const char* from_label, uint32_t to, const char* to_label)
    {
        edges.push_back(ages_pcg_edge_def{find_pin(from, ages_name_id(from_label), AGES_PCG_PIN_OUT),
                                          find_pin(to, ages_name_id(to_label), AGES_PCG_PIN_IN)});
    }
    void param(const char* name, int32_t type, const void* value, uint64_t size)
    {
        ages_pcg_param_def p = {};
        p.name_id = ages_name_id(name);
        p.type = type;
        p.default_offset = data(value, size);
        params.push_back(p);
    }
    void radius(uint32_t grid_m, double generation, double cleanup)
    {
        ages_pcg_grid_radius r = {};
        r.grid_m = grid_m;
        r.generation_radius = generation;
        r.cleanup_radius = cleanup;
        radii.push_back(r);
    }

    std::vector<uint8_t> build() const
    {
        // Group pins by node; edges are remapped to the new indices.
        std::vector<uint32_t> remap(pin_defs.size(), AGES_PCG_NONE);
        std::vector<ages_pcg_pin_def> pins_out;
        std::vector<ages_pcg_node_def> nodes_out = nodes;
        for (uint32_t n = 0; n < nodes_out.size(); ++n) {
            nodes_out[n].pin_begin = uint32_t(pins_out.size());
            for (uint32_t i = 0; i < pin_defs.size(); ++i) {
                if (pin_defs[i].node != n) continue;
                remap[i] = uint32_t(pins_out.size());
                pins_out.push_back(pin_defs[i]);
            }
            nodes_out[n].pin_count = uint32_t(pins_out.size()) - nodes_out[n].pin_begin;
        }
        std::vector<ages_pcg_edge_def> edges_out = edges;
        for (ages_pcg_edge_def& e : edges_out) {
            if (e.from_pin < remap.size()) e.from_pin = remap[e.from_pin];
            if (e.to_pin < remap.size()) e.to_pin = remap[e.to_pin];
        }

        ages_pcg_graph_header h = {};
        h.magic = AGES_PCG_GRAPH_MAGIC;
        h.version = AGES_PCG_GRAPH_VERSION;
        h.header_size = sizeof h;
        h.flags = flags;
        h.node_count = uint32_t(nodes_out.size());
        h.pin_count = uint32_t(pins_out.size());
        h.edge_count = uint32_t(edges_out.size());
        h.param_count = uint32_t(params.size());
        h.radius_count = uint32_t(radii.size());
        h.input_node = input_;
        h.output_node = output_;
        h.default_grid_m = default_grid_m;
        h.settings_size = settings.size();
        h.strings_size = strings.size();
        h.name = 0;

        std::vector<uint8_t> blob(sizeof h, 0);
        auto section = [&blob](const void* p, size_t size) {
            while (blob.size() & 7u) blob.push_back(0);
            const uint8_t* b = static_cast<const uint8_t*>(p);
            if (size) blob.insert(blob.end(), b, b + size);
        };
        section(nodes_out.data(), nodes_out.size() * sizeof(ages_pcg_node_def));
        section(pins_out.data(), pins_out.size() * sizeof(ages_pcg_pin_def));
        section(edges_out.data(), edges_out.size() * sizeof(ages_pcg_edge_def));
        section(params.data(), params.size() * sizeof(ages_pcg_param_def));
        section(radii.data(), radii.size() * sizeof(ages_pcg_grid_radius));
        section(settings.data(), settings.size());
        section(strings.data(), strings.size());
        h.total_size = blob.size();
        memcpy(blob.data(), &h, sizeof h);
        return blob;
    }

private:
    uint32_t input_ = AGES_PCG_NONE;
    uint32_t output_ = AGES_PCG_NONE;
};

#endif

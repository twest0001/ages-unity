// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Operations.h (via custom_program.h)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* A hand assembler for model blobs, for tests of the loader and the VM without
 * the compiler. */
#pragma once

#include <cstring>
#include <vector>

#include "ages/epic/custom_program.h"
#include "ages/ages_anim_types.h"

namespace blobtest {

using namespace ages::custom;

struct Writer {
    std::vector<uint8_t> sections[SEC_COUNT];
    std::vector<uint32_t> offsets;
    uint32_t state_count = 0;

    Writer()
    {
        op(OpType::None, DataType::None);
        StateRec state = {};
        std::strcpy(state.name, "default");
        add(SEC_STATES, state);
        state_count = 1;
    }

    template <class T>
    uint32_t add(Section s, const T& value)
    {
        const uint32_t index = uint32_t(sections[s].size() / sizeof(T));
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&value);
        sections[s].insert(sections[s].end(), p, p + sizeof(T));
        return index;
    }
    uint64_t bytes(Section s, const void* data, size_t n)
    {
        const uint64_t at = sections[s].size();
        const uint8_t* p = static_cast<const uint8_t*>(data);
        sections[s].insert(sections[s].end(), p, p + n);
        return at;
    }

    Address op(OpType type, DataType result, const void* args = nullptr, size_t n = 0)
    {
        const OpHeader h = {uint16_t(type), uint8_t(result), 0};
        offsets.push_back(uint32_t(sections[SEC_CODE].size()));
        bytes(SEC_CODE, &h, sizeof h);
        if (n) bytes(SEC_CODE, args, n);
        return Address(offsets.size() - 1);
    }
    template <class T>
    Address op(OpType type, DataType result, const T& args)
    {
        return op(type, result, &args, sizeof args);
    }
    /* Fixed arguments followed by a list. */
    template <class T, class E>
    Address op_list(OpType type, DataType result, const T& args, const std::vector<E>& tail)
    {
        std::vector<uint8_t> data(sizeof(T) + tail.size() * sizeof(E));
        std::memcpy(data.data(), &args, sizeof(T));
        if (!tail.empty()) std::memcpy(data.data() + sizeof(T), tail.data(), tail.size() * sizeof(E));
        return op(type, result, data.data(), data.size());
    }

    uint32_t param(const char* name, int32_t type, float f0 = 0.0f, int32_t i = 0)
    {
        ParamRec p = {};
        p.name_id = ages_name_id(name);
        p.type = type;
        p.max_value = 1.0f;
        p.default_value.type = type;
        p.default_value.i = i;
        p.default_value.f[0] = f0;
        std::strncpy(p.name, name, sizeof(p.name) - 1);
        return add(SEC_PARAMS, p);
    }

    /* A single triangle without a skeleton. */
    uint32_t triangle(float size)
    {
        const float positions[9] = {0, 0, 0, size, 0, 0, 0, size, 0};
        const uint32_t indices[3] = {0, 1, 2};
        MeshRec r = {};
        r.vertex_count = 3;
        r.index_count = 3;
        r.streams = (1u << STREAM_POSITIONS) | (1u << STREAM_INDICES);
        r.offset[STREAM_POSITIONS] = bytes(SEC_MESH_DATA, positions, sizeof positions);
        r.offset[STREAM_INDICES] = bytes(SEC_MESH_DATA, indices, sizeof indices);
        return add(SEC_MESHES, r);
    }

    /* Returns 8-byte aligned storage; the blob is size() * 8 bytes or less. */
    std::vector<uint64_t> finish(Address root, uint32_t components, uint64_t* out_size)
    {
        sections[SEC_OP_OFFSETS].clear();
        for (uint32_t o : offsets) add(SEC_OP_OFFSETS, o);

        ModelHeader header = {};
        header.op_count = uint32_t(offsets.size());
        header.root = root;
        header.component_count = components;
        header.state_count = state_count;
        std::vector<uint8_t> blob(sizeof(ages_asset_header) + sizeof(ModelHeader), 0);
        for (uint32_t s = 0; s < SEC_COUNT; ++s) {
            while (blob.size() & 7u) blob.push_back(0);
            header.sections[s].offset = blob.size();
            header.sections[s].size = sections[s].size();
            blob.insert(blob.end(), sections[s].begin(), sections[s].end());
        }
        std::memcpy(blob.data() + sizeof(ages_asset_header), &header, sizeof header);

        ages_asset_header asset = {};
        asset.magic = AGES_ASSET_CUSTOM_MODEL;
        asset.version = CUSTOM_MODEL_VERSION;
        asset.total_size = blob.size();
        uint64_t h = 14695981039346656037ull;
        for (size_t i = sizeof(asset); i < blob.size(); ++i) { h ^= blob[i]; h *= 1099511628211ull; }
        asset.content_hash = h;
        std::memcpy(blob.data(), &asset, sizeof asset);

        *out_size = blob.size();
        std::vector<uint64_t> aligned((blob.size() + 7) / 8, 0);
        std::memcpy(aligned.data(), blob.data(), blob.size());
        return aligned;
    }
};

} // namespace blobtest

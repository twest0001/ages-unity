// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// DESIGN.md section 12, data side: what the runtime (src/) sees of the data items
// that the ported code (epic/) creates, and the constructors it calls for host
// sources.
//
// Lifetime rules
//  - Data items are immutable once published. `refs` is changed only in MAIN calls.
//  - A new item has refs == 0 and crc == 0. The runtime adds a reference when it
//    commits the publish (OutputSink::publish) or when it takes a source copy.
//  - An item that holds other items (composites) lists each child with
//    OutputSink::retain(child) in the task that creates it, and calls
//    data_release(child) from its destroy().
#ifndef AGES_PCG_IFACE_DATA_HPP
#define AGES_PCG_IFACE_DATA_HPP

#include <stdint.h>

#include "ages/ages_pcg.h"
#include "ages/core/host.hpp"

namespace ages {
namespace pcg {

struct Strings;

// Tags are ages_name_id values of the tag text ("Name" or "Name:Value").
constexpr uint32_t kMaxDataTags = 16;
struct TagList {
    uint32_t count = 0;
    uint32_t ids[kMaxDataTags] = {};

    bool has(uint32_t id) const
    {
        for (uint32_t i = 0; i < count; ++i)
            if (ids[i] == id) return true;
        return false;
    }
    // False when the list is full. Adding a present tag succeeds.
    bool add(uint32_t id)
    {
        if (has(id)) return true;
        if (count == kMaxDataTags) return false;
        ids[count++] = id;
        return true;
    }
    void remove(uint32_t id)
    {
        for (uint32_t i = 0; i < count; ++i) {
            if (ids[i] != id) continue;
            for (uint32_t j = i + 1; j < count; ++j) ids[j - 1] = ids[j];
            --count;
            return;
        }
    }
};

struct Data;  // ref-counted, immutable after publish

struct DataVTable {
    uint32_t kind;  // AGES_PCG_DATA_* (one bit)
    void (*destroy)(Data*, ages::Host&);
    uint64_t (*memory_bytes)(const Data*);
    uint64_t (*element_count)(const Data*);
    uint32_t (*content_crc)(const Data*);  // full content hash (CONTENT_CRC nodes)
    ages_pcg_dbox (*bounds)(const Data*);  // empty box for non-spatial kinds
    // inspection: fills ABI structs; null when the kind has no such view
    ages_result (*info_attributes)(const Data*, ages_pcg_attr_info*, uint32_t cap, uint32_t* n);
    ages_result (*read_points)(const Data*, uint64_t first, ages_pcg_point*, uint32_t cap, uint32_t* n);
    ages_result (*read_values)(const Data*, uint32_t name_id, int32_t domain, uint64_t first, ages_view out,
                               uint32_t* n);
};

struct Data {
    const DataVTable* vt;
    uint32_t refs;  // touched only in MAIN
    uint32_t crc;   // set at publish (key-derived or content)
    TagList tags;
};

// MAIN only (destroy functions run in MAIN).
inline void data_retain(Data* d) { ++d->refs; }
inline void data_release(Data* d, ages::Host& host)
{
    if (d && (d->refs == 0 || --d->refs == 0)) d->vt->destroy(d, host);
}

inline ages_pcg_dbox empty_box()
{
    return ages_pcg_dbox{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
}
inline bool box_is_empty(const ages_pcg_dbox& b)
{
    return b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z;
}

// ---- source constructors ----------------------------------------------------
// Everything a constructor needs besides the kind's descriptor. The descriptor's
// arrays are valid only during the call; copy what is kept. The runtime sets the
// item's crc (from source id and revision) and takes the reference.
struct SourceBuild {
    ages::Host* host;
    const ages_space* space;
    Strings* strings;  // intern() for STRING columns and tag text
    ages_pcg_dtransform transform;  // local -> world
    TagList tags;                   // copy into Data::tags
    uint64_t source_id;
};

// MAIN. On success *out is a new item (refs 0). Return AGES_ERR_INVALID_ARG for a
// bad descriptor (counts, null pointers, non-finite values) without allocating.
struct DataRegistry {
    ages_result (*heightfield)(const SourceBuild&, const ages_pcg_heightfield_desc&, Data** out);
    ages_result (*spline)(const SourceBuild&, const ages_pcg_spline_desc&, Data** out);
    ages_result (*volume)(const SourceBuild&, const ages_pcg_volume_desc&, Data** out);
    ages_result (*mesh)(const SourceBuild&, const ages_pcg_mesh_desc&, Data** out);
    ages_result (*points)(const SourceBuild&, const ages_pcg_points_desc&, Data** out);
    ages_result (*params)(const SourceBuild&, const ages_pcg_params_desc&, Data** out);
};

void register_data_kinds(DataRegistry&);  // defined in epic/data/registry.cpp

}  // namespace pcg
}  // namespace ages

#endif

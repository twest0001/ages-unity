// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Hierarchy cook, blob validation and the per-instance storage behind
// ages::rigvm::Hierarchy (internal/ages/rigvm/vm.hpp).
#ifndef AGES_RIGVM_HIERARCHY_HPP
#define AGES_RIGVM_HIERARCHY_HPP

#include "ages/core/host.hpp"
#include "ages/rigvm/vm.hpp"

namespace ages {
namespace rigvm {

struct HierarchyView {
    const ages_rigvm_hierarchy_header* header;
    const ages_rigvm_element_record* elements;
    const char* strings;
};

#define AGES_RIGVM_LOCAL_VALID 1u
#define AGES_RIGVM_MODEL_VALID 2u

struct Hierarchy::Data {
    HierarchyView view;
    ages_transform* local;          // [element_count]
    ages_transform* model;          // [element_count]
    ages_transform* value;          // controls and curves
    ages_transform* initial_model;  // [element_count]
    uint32_t* by_name;              // element indices sorted by (kind, name_id)
    uint8_t* flags;                 // AGES_RIGVM_*_VALID
    uint8_t* mark;                  // scratch for descendant walks
};

// MAIN. Checks the desc and writes an AGES_ASSET_RIGVM_HIERARCHY blob.
ages_result hierarchy_cook(Host host, const ages_rigvm_hierarchy_desc* desc, const ages_writer* out);
// Full validation of an untrusted blob; fills the view.
ages_result hierarchy_open(const void* blob, uint64_t size, HierarchyView* out);

// Bytes of per-instance storage, and its set-up in a 16-byte aligned block.
uint64_t hierarchy_bytes(const HierarchyView& view);
void hierarchy_init(Hierarchy::Data& data, const HierarchyView& view, void* memory);
// Every element back to its initial transform and value.
void hierarchy_reset(Hierarchy::Data& data);

// Takes the host pose ([bone_count] LOCAL, and [curve_count] values or null).
// Nulls and controls keep their local transforms, so they follow their parents.
void hierarchy_set_pose(Hierarchy::Data& data, const ages_transform* bones, const float* curves);
void hierarchy_get_pose(Hierarchy::Data& data, ages_transform* bones, float* curves);
// Resolves every cached transform, so later reads write nothing.
void hierarchy_resolve(Hierarchy::Data& data);

}  // namespace rigvm
}  // namespace ages

#endif

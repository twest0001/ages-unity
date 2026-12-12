// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Retargeter (ARTG) blobs: cooking, validation and the runtime view.
#ifndef AGES_RETARGET_RETARGETER_ASSET_HPP
#define AGES_RETARGET_RETARGETER_ASSET_HPP

#include "ages/animcore/asset_blob.hpp"
#include "epic/retarget/processor.hpp"
#include "src/rig_asset.hpp"

namespace ages {
namespace retarget {

constexpr uint32_t kMaxRetargetPoses = 64;  // per side
constexpr uint32_t kMaxFloorToes = 16;      // per chain

struct RigRef {
    ages_asset_id id;
    const RigAsset* rig;
};

// Resolves the rigs a retargeter refers to (the library context implements it).
struct RigSource {
    void* user;
    bool (*by_id)(void* user, ages_asset_id id, RigRef* out);
    bool (*by_hash)(void* user, uint64_t content_hash, RigRef* out);
};

struct RetargeterAsset {
    rt::RetargetDef def;
    rt::OpDef ops[AGES_RETARGET_MAX_OPS];
    rt::PoseDef poses[2][kMaxRetargetPoses];
    int32_t chain_map[AGES_RETARGET_MAX_CHAINS];
    ages_asset_id rig_id[2];
    ages_asset_id ik_rig_id[AGES_RETARGET_MAX_OPS];  // 0 = no extra reference
};

ages_result retargeter_cook_blob(Host host, const RigSource& rigs, const ages_retargeter_desc& desc,
                                 const ages_writer* out);
// Full validation of a blob; fills `out` if not null.
ages_result retargeter_parse(const RigSource& rigs, const void* blob, uint64_t size, RetargeterAsset* out);

}  // namespace retarget
}  // namespace ages

#endif

// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Collision/MeshContactGenerator.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_MESH_CONTACTS_HPP
#define AGES_PHYS_CORE_MESH_CONTACTS_HPP

#include "manifold.hpp"

namespace ages {
namespace phys {
namespace core {

// Contacts of a convex shape (B, placed in mesh space by xf) against a mesh or
// height field (A). Points live in scratch until its next use; returns the count.
// Contacts of a convex shape against a mesh or height field, in mesh space with the
// mesh as A. out_points is spare (used when scratch holds no more) or scratch memory.
int32_t mesh_contacts(const GeomRef& mesh, const SupportShape& shape, const AABB3& shape_local_bounds,
                      const RelativeXf& xf, const ManifoldSettings& settings, ContactScratch* scratch,
                      PairContact* spare, int32_t spare_capacity, PairContact*& out_points);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif

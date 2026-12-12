// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/MassProperties.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef AGES_PHYS_CORE_MASS_HPP
#define AGES_PHYS_CORE_MASS_HPP

#include "ages/phys/math.hpp"

namespace ages {
namespace phys {
namespace core {

struct Sym33 {   // symmetric inertia tensor
    Real xx, yy, zz, xy, xz, yz;
};
Sym33 rotate_inertia(const Rotation3& r, const Vec3& diagonal);
// TransformToLocalSpace: principal moments and the rotation taking their axes to
// the tensor's frame.
void diagonalize_inertia(const Sym33& inertia, Vec3& out_diagonal, Rotation3& out_rotation);
Rotation3 rotation_from_axes(const Vec3& x, const Vec3& y, const Vec3& z);

}  // namespace core
}  // namespace phys
}  // namespace ages

#endif

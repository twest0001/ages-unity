// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Mathematics;
using UnityEngine;

namespace Ages.IK
{
    // The generated descriptor lays its arrays of structs out as limbs_0, limbs_1 ...: these read them by index.
    public unsafe partial struct AgesIkxCharacterDesc
    {
        public ref AgesIkxLimbDesc Limb(int i) { fixed (AgesIkxLimbDesc* p = &limbs_0) return ref p[i]; }
        public ref AgesIkxHandDesc Hand(int i) { fixed (AgesIkxHandDesc* p = &hands_0) return ref p[i]; }
        public ref AgesIkxFootDesc Foot(int i) { fixed (AgesIkxFootDesc* p = &feet_0) return ref p[i]; }
        public ref AgesIkxAimDesc Aim(int i) { fixed (AgesIkxAimDesc* p = &aims_0) return ref p[i]; }
    }

    static class IkConvert
    {
        public static AgesVec3 V(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static AgesQuat Q(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Vector3 V(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static Quaternion Q(AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);

        public static AgesTransform T(Vector3 p, Quaternion q) =>
            new AgesTransform { pos = V(p), rot = Q(q), scale = new AgesVec3 { x = 1, y = 1, z = 1 } };
    }
}

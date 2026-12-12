// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    internal static class NavConvert
    {
        public static AgesVec3 ToAges(this Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(this AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToAges(this Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
    }
}

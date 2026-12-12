// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>Unity values as the library's structs. Unity is the library's host space.</summary>
    public static class WindMath
    {
        public static AgesVec3 ToNative(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToUnity(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToNative(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion ToUnity(AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);

        public static AgesTransform ToNative(Vector3 position, Quaternion rotation, Vector3 scale) =>
            new AgesTransform { rot = ToNative(rotation), pos = ToNative(position), scale = ToNative(scale) };

        public static AgesTransform ToNative(Transform t) => ToNative(t.position, t.rotation, t.lossyScale);
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>
    /// Unmanaged memory for baking setups into the native structs. The library copies a
    /// setup (curves included) during the call, so dispose as soon as the call returns.
    /// </summary>
    public sealed unsafe class DescScratch : IDisposable
    {
        public const int CurvePoints = 32;

        readonly List<IntPtr> _blocks = new List<IntPtr>();

        public T* Alloc<T>(int count) where T : unmanaged
        {
            long bytes = Math.Max(1, count) * (long)sizeof(T);
            void* p = UnsafeUtility.Malloc(bytes, 16, Allocator.Persistent);
            UnsafeUtility.MemClear(p, bytes);
            _blocks.Add((IntPtr)p);
            return (T*)p;
        }

        /// <summary>
        /// Samples an AnimationCurve at <see cref="CurvePoints"/> even steps from its first
        /// to its last key. No keys gives an unset curve.
        /// </summary>
        public AgesVehicleCurve Curve(AnimationCurve curve)
        {
            if (curve == null || curve.length == 0) return default;
            float lo = curve[0].time, hi = curve[curve.length - 1].time;
            int n = hi > lo ? CurvePoints : 1;
            var points = Alloc<AgesVehicleCurvePoint>(n);
            for (int i = 0; i < n; i++)
            {
                float x = n == 1 ? lo : Mathf.Lerp(lo, hi, i / (float)(n - 1));
                points[i] = new AgesVehicleCurvePoint { x = x, y = curve.Evaluate(x) };
            }
            return new AgesVehicleCurve { points = points, count = (uint)n };
        }

        public void Dispose()
        {
            foreach (var p in _blocks) UnsafeUtility.Free((void*)p, Allocator.Persistent);
            _blocks.Clear();
        }
    }

    public static class VehicleMath
    {
        public static AgesVec3 ToAges(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 ToVector(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToAges(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion ToQuaternion(AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);
    }
}

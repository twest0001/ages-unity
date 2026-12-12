// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.CompilerServices;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Native memory that lives for one cook call.</summary>
    internal sealed unsafe class AgesArena : IDisposable
    {
        readonly List<IntPtr> _blocks = new List<IntPtr>();

        /// <summary>Zeroed, 16-byte aligned.</summary>
        public byte* Alloc(int size)
        {
            var p = UnsafeUtility.Malloc(Math.Max(size, 1), 16, Allocator.Persistent);
            UnsafeUtility.MemClear(p, Math.Max(size, 1));
            _blocks.Add((IntPtr)p);
            return (byte*)p;
        }

        public T* Alloc<T>(int count) where T : unmanaged => (T*)Alloc(sizeof(T) * count);

        /// <summary>A NUL-terminated UTF-8 copy; null for an empty string.</summary>
        public byte* Utf8(string s)
        {
            if (string.IsNullOrEmpty(s)) return null;
            var bytes = System.Text.Encoding.UTF8.GetBytes(s);
            var p = Alloc(bytes.Length + 1);
            fixed (byte* source = bytes) UnsafeUtility.MemCpy(p, source, bytes.Length);
            return p;
        }

        public void Dispose()
        {
            foreach (var p in _blocks) UnsafeUtility.Free((void*)p, Allocator.Persistent);
            _blocks.Clear();
        }
    }

    /// <summary>What names in the settings refer to.</summary>
    internal sealed class AgesPackContext
    {
        public AgesRig targetRig;
        public AgesRig sourceRig;
        public AgesRetargeter retargeter;
        /// <summary>The side AgesSide.CopyFrom stands for.</summary>
        public AgesSide copyFrom = AgesSide.Target;

        public AgesRig Rig(AgesSide side)
        {
            if (side == AgesSide.CopyFrom) side = copyFrom;
            return side == AgesSide.Source ? sourceRig : targetRig;
        }

        public int Bone(string name, AgesSide side, string where)
        {
            if (string.IsNullOrEmpty(name)) return AgesAnimTypesH.AGES_ANIM_NO_BONE;
            var skeleton = Rig(side)?.skeleton;
            int i = skeleton != null ? skeleton.FindBone(name) : -1;
            if (i < 0) throw new InvalidOperationException($"{where}: no bone '{name}' in {(skeleton ? skeleton.name : "the skeleton")}");
            return i;
        }

        public uint Goal(string name, string where)
        {
            int i = targetRig != null ? targetRig.FindGoal(name) : -1;
            if (i < 0)
                throw new InvalidOperationException(string.IsNullOrEmpty(name) ? $"{where}: pick a goal" : $"{where}: the rig has no goal '{name}'");
            return (uint)i;
        }

        public string Chain(string name, AgesSide side, string where)
        {
            if (string.IsNullOrEmpty(name)) return name;
            var rig = Rig(side);
            if (rig != null && rig.FindChain(name) < 0)
                throw new InvalidOperationException($"{where}: {rig.name} has no chain '{name}'");
            return name;
        }
    }

    /// <summary>
    /// Fills a generated native struct from an authoring object, field by field:
    /// native snake_case matches managed camelCase, and the managed field's
    /// attributes say what a name or number means.
    /// </summary>
    internal static unsafe class AgesSettingsPacker
    {
        const BindingFlags Fields = BindingFlags.Instance | BindingFlags.Public;

        public static void* Pack(AgesArena arena, AgesSettings settings, AgesPackContext context)
        {
            var type = settings.NativeType;
            var p = arena.Alloc(UnsafeUtility.SizeOf(type));
            // Pin ops say which skeleton their "copy from" bones belong to.
            context.copyFrom = settings is PinBoneOp pin && pin.copyFromSkeleton == AgesSkeletonSide.Source
                ? AgesSide.Source : AgesSide.Target;
            Fill(arena, settings, type, p, context);
            return p;
        }

        static void Fill(AgesArena arena, object source, Type native, byte* destination, AgesPackContext context)
        {
            foreach (var field in native.GetFields(Fields))
            {
                string name = field.Name;
                int offset = UnsafeUtility.GetFieldOffset(field);
                if (name == "size") *(uint*)(destination + offset) = (uint)UnsafeUtility.SizeOf(native);
                else if (name == "version") *(uint*)(destination + offset) = 1u; // every settings struct is at version 1
                else if (name.StartsWith("_", StringComparison.Ordinal) || name.EndsWith("_count", StringComparison.Ordinal)) continue;
                else
                {
                    var from = source.GetType().GetField(Camel(name), Fields)
                        ?? throw new InvalidOperationException($"{source.GetType().Name} has no field for {native.Name}.{name}");
                    Write(arena, source, from, native, field, destination, context);
                }
            }
        }

        static void Write(AgesArena arena, object source, FieldInfo from, Type native, FieldInfo field,
            byte* destination, AgesPackContext context)
        {
            var value = from.GetValue(source);
            byte* at = destination + UnsafeUtility.GetFieldOffset(field);
            var type = field.FieldType;
            string where = $"{source.GetType().Name}.{from.Name}";
            var bone = from.GetCustomAttribute<AgesBoneAttribute>();
            bool degrees = from.GetCustomAttribute<AgesDegreesAttribute>() != null;
            float unit = degrees ? Mathf.Deg2Rad : 1f;

            var buffer = field.GetCustomAttribute<FixedBufferAttribute>();
            if (buffer != null)
            {
                if (value is AgesAxisLimits limits)
                {
                    ((int*)at)[0] = (int)limits.x;
                    ((int*)at)[1] = (int)limits.y;
                    ((int*)at)[2] = (int)limits.z;
                }
                else
                {
                    var v = (Vector3)value * unit;
                    ((float*)at)[0] = v.x;
                    ((float*)at)[1] = v.y;
                    ((float*)at)[2] = v.z;
                }
            }
            else if (type.IsPointer) WritePointer(arena, source, from, value, native, field, destination, context, where);
            else if (type == typeof(float)) *(float*)at = Convert.ToSingle(value) * unit;
            else if (type == typeof(int))
                *(int*)at = bone != null ? context.Bone((string)value, bone.side, where) : Convert.ToInt32(value);
            else if (type == typeof(uint))
            {
                if (from.GetCustomAttribute<AgesGoalAttribute>() != null) *(uint*)at = context.Goal((string)value, where);
                else if (from.GetCustomAttribute<AgesCurveAttribute>() != null)
                    *(uint*)at = string.IsNullOrEmpty((string)value) ? 0u : AgesCore.NameId((string)value);
                else *(uint*)at = Convert.ToUInt32(value);
            }
            else if (type == typeof(ulong)) *(ulong*)at = value is AgesRig rig && rig != null ? rig.Id : 0UL;
            else if (type == typeof(AgesVec3)) *(AgesVec3*)at = AgesPose.Vec((Vector3)value);
            else if (type == typeof(AgesQuat)) *(AgesQuat*)at = AgesPose.Quat(Quaternion.Euler((Vector3)value));
            else if (type == typeof(AgesTransform))
            {
                var o = (AgesOffset)value;
                *(AgesTransform*)at = AgesPose.Make((Vector3)o.position, Quaternion.Euler(o.rotation), (Vector3)o.scale);
            }
            else throw new InvalidOperationException($"{where}: cannot write a {type.Name}");
        }

        static void WritePointer(AgesArena arena, object source, FieldInfo from, object value, Type native,
            FieldInfo field, byte* destination, AgesPackContext context, string where)
        {
            byte** at = (byte**)(destination + UnsafeUtility.GetFieldOffset(field));
            var element = field.FieldType.GetElementType();
            if (element == typeof(byte)) // a name
            {
                var chain = from.GetCustomAttribute<AgesChainAttribute>();
                var text = (string)value;
                *at = arena.Utf8(chain != null ? context.Chain(text, chain.side, where) : text);
                return;
            }

            var list = (IList)value;
            string countName = from.GetCustomAttribute<AgesCountAttribute>()?.field ?? field.Name.TrimEnd('s') + "_count";
            var count = native.GetField(countName, Fields)
                ?? throw new InvalidOperationException($"{native.Name} has no field {countName}");
            int n = list?.Count ?? 0;
            *(uint*)(destination + UnsafeUtility.GetFieldOffset(count)) = (uint)n;
            if (n == 0) return;

            if (element == typeof(int))
            {
                var side = from.GetCustomAttribute<AgesBoneAttribute>()?.side ?? AgesSide.Target;
                var indices = arena.Alloc<int>(n);
                for (int i = 0; i < n; i++) indices[i] = context.Bone((string)list[i], side, where);
                *at = (byte*)indices;
                return;
            }

            int stride = UnsafeUtility.SizeOf(element);
            var items = arena.Alloc(stride * n);
            for (int i = 0; i < n; i++) Fill(arena, list[i], element, items + (long)i * stride, context);
            *at = items;
        }

        static string Camel(string snake)
        {
            var parts = snake.Split('_');
            for (int i = 1; i < parts.Length; i++)
                if (parts[i].Length > 0) parts[i] = char.ToUpperInvariant(parts[i][0]) + parts[i].Substring(1);
            return string.Concat(parts);
        }
    }
}

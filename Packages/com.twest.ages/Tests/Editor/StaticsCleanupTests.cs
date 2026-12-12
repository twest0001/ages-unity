// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using NUnit.Framework;

namespace Ages.Tests
{
    /// <summary>
    /// Entering Play mode without a domain reload resets every static field that is not marked
    /// [NoAutoStaticsCleanup]. A static that holds native memory (a NativeArray, a GraphicsBuffer, or a
    /// list of objects that own one) then loses it without a Dispose: the allocation leaks, and Unity reports it as
    /// "Leak Detected : Persistent allocates N individual allocations" at the next domain reload.
    /// </summary>
    public class StaticsCleanupTests
    {
        const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
        const BindingFlags Instance = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;

        static bool IsAges(Assembly a)
        {
            string n = a.GetName().Name;
            return (n.StartsWith("Ages") || n.StartsWith("VirtualGeometry")) && !n.Contains(".Tests");
        }

        static IEnumerable<Type> TypesOf(Assembly a)
        {
            try { return a.GetTypes(); }
            catch (ReflectionTypeLoadException e) { return e.Types.Where(t => t != null); }
        }

        static bool Kept(MemberInfo m) =>
            m.GetCustomAttributes(false).Any(a => a.GetType().Name == "NoAutoStaticsCleanupAttribute");

        static bool KeptAcrossPlay(FieldInfo f)
        {
            if (Kept(f) || f.DeclaringType.Assembly.GetCustomAttributes(false).Any(a => a.GetType().Name == "NoAutoStaticsCleanupAttribute"))
                return true;
            for (var t = f.DeclaringType; t != null; t = t.DeclaringType)
                if (Kept(t)) return true;
            return false;
        }

        /// <summary>A Unity.Collections container (a value type with IsCreated and Dispose), or a GPU buffer:
        /// Unity counts live GraphicsBuffers and ComputeBuffers as Persistent allocations too.</summary>
        static bool IsNativeContainer(Type t) =>
            t == typeof(UnityEngine.GraphicsBuffer) || t == typeof(UnityEngine.ComputeBuffer) ||
            t.IsValueType && t.Namespace != null && t.Namespace.StartsWith("Unity.Collections") &&
            t.GetProperty("IsCreated") != null && t.GetMethod("Dispose", Type.EmptyTypes) != null;

        /// <summary>Whether a value of this type can own native memory, looking through collections and AGES types.</summary>
        static bool HoldsNative(Type t, int depth, HashSet<Type> path)
        {
            t = Nullable.GetUnderlyingType(t) ?? t;
            if (IsNativeContainer(t)) return true;
            if (depth == 0 || t.IsPrimitive || t.IsEnum || t.IsPointer || t == typeof(string) ||
                typeof(Delegate).IsAssignableFrom(t) || typeof(UnityEngine.Object).IsAssignableFrom(t))
                return false;
            if (!path.Add(t)) return false;
            try
            {
                if (t.IsArray) return HoldsNative(t.GetElementType(), depth - 1, path);
                if (t.IsGenericType && t.Namespace != null && t.Namespace.StartsWith("System"))
                    return t.GetGenericArguments().Any(g => HoldsNative(g, depth - 1, path));
                if (!IsAges(t.Assembly)) return false;
                return t.GetFields(Instance).Any(f => HoldsNative(f.FieldType, depth - 1, path));
            }
            finally { path.Remove(t); }
        }

        [Test]
        public void EveryStaticThatOwnsNativeMemoryIsKeptAcrossPlayMode()
        {
            var types = AppDomain.CurrentDomain.GetAssemblies().Where(IsAges).SelectMany(TypesOf).ToList();
            Assert.Greater(types.Count, 0, "found no AGES assemblies");
            var reset = new List<string>();
            foreach (var t in types)
            {
                if (t.ContainsGenericParameters) continue;
                foreach (var f in t.GetFields(BindingFlags.Static | Declared))
                {
                    if (f.IsLiteral || KeptAcrossPlay(f)) continue;
                    if (!HoldsNative(f.FieldType, 4, new HashSet<Type>())) continue;
                    reset.Add($"{t.FullName}.{f.Name} ({f.FieldType.Name})");
                }
            }
            Assert.IsEmpty(reset,
                "these statics can own native memory, and entering Play mode without a domain reload resets them " +
                "without a Dispose (a Persistent leak at the next reload). Mark the field or its class " +
                "[Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] and free the memory on " +
                "beforeAssemblyReload and Application.quitting:\n  " + string.Join("\n  ", reset));
        }
    }
}

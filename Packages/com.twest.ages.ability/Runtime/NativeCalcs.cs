// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// Marks a calculation written in C#. The method is static, has this signature and
    /// carries [AOT.MonoPInvokeCallback(typeof(NativeCalcFn))]:
    ///   static int Name(void* user, AgesAbCalcArgs* args, AgesAbCalcResult* result)
    /// It runs on the main thread only and must not call back into the library.
    /// </summary>
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class NativeCalcAttribute : Attribute
    {
        public readonly string Name;
        public NativeCalcAttribute(string name) => Name = name;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public unsafe delegate int NativeCalcFn(void* user, AgesAbCalcArgs* args, AgesAbCalcResult* result);

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class NativeCalcs
    {
        static Dictionary<string, NativeCalcFn> s_Methods;
        static readonly Dictionary<string, IntPtr> s_Pointers = new Dictionary<string, IntPtr>();

        public static IEnumerable<string> Names
        {
            get { Find(); return s_Methods.Keys; }
        }

        static void Find()
        {
            if (s_Methods != null) return;
            s_Methods = new Dictionary<string, NativeCalcFn>();
            foreach (var assembly in UnityEngine.Assemblies.CurrentAssemblies.GetLoadedAssemblies())
            {
                Type[] types;
                try { types = assembly.GetTypes(); }
                catch (ReflectionTypeLoadException e) { types = e.Types; }
                if (assembly.GetName().Name.StartsWith("Unity", StringComparison.Ordinal) ||
                    assembly.GetName().Name.StartsWith("System", StringComparison.Ordinal)) continue;
                foreach (var type in types)
                {
                    if (type == null) continue;
                    foreach (var m in type.GetMethods(BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic))
                    {
                        var a = m.GetCustomAttribute<NativeCalcAttribute>();
                        if (a == null) continue;
                        var fn = (NativeCalcFn)Delegate.CreateDelegate(typeof(NativeCalcFn), m, false);
                        if (fn == null) Debug.LogError($"[ages] [NativeCalc(\"{a.Name}\")] {type}.{m.Name} has the wrong signature");
                        else s_Methods[a.Name] = fn;
                    }
                }
            }
        }

        internal static void BindAll(AgesAbilityApi* api, void* ctx)
        {
            foreach (ulong id in AssetStore.Ids)
            {
                if (!(AssetStore.Asset(id) is CalcFormula calc) || !calc.IsNative) continue;
                Find();
                if (!s_Methods.TryGetValue(calc.nativeName, out var fn))
                {
                    Debug.LogError($"[ages] {calc.name}: no [NativeCalc(\"{calc.nativeName}\")] method", calc);
                    continue;
                }
                if (!s_Pointers.TryGetValue(calc.nativeName, out var p))
                    s_Pointers[calc.nativeName] = p = Marshal.GetFunctionPointerForDelegate(fn);
                api->calc_bind_native(ctx, id,
                    (delegate* unmanaged[Cdecl]<void*, AgesAbCalcArgs*, AgesAbCalcResult*, int>)p, null);
            }
        }
    }
}

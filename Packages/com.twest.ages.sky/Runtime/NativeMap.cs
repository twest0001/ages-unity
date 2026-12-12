// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Reflection;
using Ages;
using UnityEngine;

namespace Ages.Sky
{
    /// <summary>A serialized field that has no native twin (the mapper skips it).</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class NotNativeAttribute : Attribute { }

    /// <summary>
    /// Copies a serializable settings class to and from the generated native struct.
    /// Field names correspond: camelCase here is snake_case there. A name ending in
    /// "Deg" maps to the "_rad" field, a <see cref="Color"/> (edited in sRGB) to the
    /// linear ages_sky_rgb, bool and enums to 32-bit integers, and a nested class to the
    /// nested struct. Conversions happen only when settings change, so reflection is fine.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class NativeMap
    {
        readonly struct Link
        {
            public readonly FieldInfo Managed, Native;
            public readonly bool Degrees;
            public Link(FieldInfo managed, FieldInfo native, bool degrees)
            {
                Managed = managed;
                Native = native;
                Degrees = degrees;
            }
        }

        static readonly Dictionary<(Type, Type), Link[]> s_Links = new Dictionary<(Type, Type), Link[]>();

        public static string SnakeCase(string name)
        {
            var s = new System.Text.StringBuilder(name.Length + 8);
            foreach (char c in name)
            {
                if (char.IsUpper(c)) s.Append('_').Append(char.ToLowerInvariant(c));
                else s.Append(c);
            }
            return s.ToString();
        }

        static Link[] Links(Type managed, Type native)
        {
            if (s_Links.TryGetValue((managed, native), out var links)) return links;
            var list = new List<Link>();
            foreach (var f in managed.GetFields(BindingFlags.Instance | BindingFlags.Public))
            {
                if (f.IsNotSerialized || f.GetCustomAttribute<NotNativeAttribute>() != null) continue;
                bool degrees = f.Name.EndsWith("Deg", StringComparison.Ordinal);
                string name = degrees ? SnakeCase(f.Name.Substring(0, f.Name.Length - 3)) + "_rad" : SnakeCase(f.Name);
                var n = native.GetField(name, BindingFlags.Instance | BindingFlags.Public);
                if (n == null) throw new InvalidOperationException($"{managed.Name}.{f.Name}: {native.Name} has no field '{name}'");
                list.Add(new Link(f, n, degrees));
            }
            links = list.ToArray();
            s_Links[(managed, native)] = links;
            return links;
        }

        /// <summary>Writes the mapped fields of <paramref name="settings"/> into <paramref name="native"/>.</summary>
        public static void ToNative<TNative>(object settings, ref TNative native) where TNative : struct
        {
            object box = native;
            Copy(settings, box, typeof(TNative));
            native = (TNative)box;
        }

        static void Copy(object settings, object box, Type nativeType)
        {
            foreach (var link in Links(settings.GetType(), nativeType))
            {
                object v = link.Managed.GetValue(settings);
                Type to = link.Native.FieldType;
                if (v is float f && link.Degrees) v = f * Mathf.Deg2Rad;
                if (to == typeof(AgesSkyRgb))
                {
                    Color c = ((Color)v).linear;
                    v = new AgesSkyRgb { r = c.r, g = c.g, b = c.b };
                }
                else if (to == typeof(AgesVec3))
                {
                    var p = (Vector3)v;
                    v = new AgesVec3 { x = p.x, y = p.y, z = p.z };
                }
                else if (to == typeof(uint))
                    v = v is bool b ? (b ? 1u : 0u) : v is Enum ? unchecked((uint)Convert.ToInt64(v)) : Convert.ToUInt32(v);
                else if (to == typeof(int))
                    v = Convert.ToInt32(v);
                else if (to != typeof(float))
                {
                    object nested = link.Native.GetValue(box);
                    Copy(v, nested, to);
                    v = nested;
                }
                link.Native.SetValue(box, v);
            }
        }

        /// <summary>Reads the mapped fields of <paramref name="native"/> into <paramref name="settings"/>.</summary>
        public static void FromNative<TNative>(in TNative native, object settings) where TNative : struct => Read(native, settings);

        static void Read(object box, object settings)
        {
            foreach (var link in Links(settings.GetType(), box.GetType()))
            {
                object v = link.Native.GetValue(box);
                Type to = link.Managed.FieldType;
                if (v is AgesSkyRgb rgb)
                {
                    var c = new Color(rgb.r, rgb.g, rgb.b, 1f).gamma;
                    c.a = 1f;
                    v = c;
                }
                else if (v is AgesVec3 p)
                    v = new Vector3(p.x, p.y, p.z);
                else if (to == typeof(bool))
                    v = (uint)v != 0;
                else if (to.IsEnum)
                    v = Enum.ToObject(to, v);
                else if (to == typeof(int))
                    v = unchecked((int)Convert.ToInt64(v));
                else if (to == typeof(uint))
                    v = Convert.ToUInt32(v);
                else if (to == typeof(float))
                    v = link.Degrees ? (float)v * Mathf.Rad2Deg : (float)v;
                else
                {
                    object nested = link.Managed.GetValue(settings) ?? Activator.CreateInstance(to);
                    Read(v, nested);
                    v = nested;
                }
                link.Managed.SetValue(settings, v);
            }
        }
    }
}

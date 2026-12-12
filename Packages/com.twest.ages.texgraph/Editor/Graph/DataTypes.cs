// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;

namespace Ages.Texgraph.Editor
{
    /// <summary>Port type of image connections.</summary>
    [Serializable]
    public struct TgImage { }

    /// <summary>Marks a generated enum with the library enum (id) it mirrors.</summary>
    [AttributeUsage(AttributeTargets.Enum)]
    internal sealed class LibraryEnumAttribute : Attribute
    {
        public readonly uint Id;
        public LibraryEnumAttribute(uint id) => Id = id;
    }

    /// <summary>The port type for each library pin type, and the values a pin takes.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class DataTypes
    {
        static Dictionary<uint, Type> s_Enums;

        /// <summary>Enum types generated from the catalogue (OpNodes.g.cs), by enum id.</summary>
        static Dictionary<uint, Type> Enums
        {
            get
            {
                if (s_Enums != null) return s_Enums;
                s_Enums = new Dictionary<uint, Type>();
                foreach (var type in typeof(DataTypes).Assembly.GetTypes())
                {
                    var attribute = type.IsEnum ? type.GetCustomAttribute<LibraryEnumAttribute>() : null;
                    if (attribute != null) s_Enums[attribute.Id] = type;
                }
                return s_Enums;
            }
        }

        /// <summary>Types a parameter variable or a constant can have.</summary>
        public static IEnumerable<Type> Constants
        {
            get
            {
                yield return typeof(float);
                yield return typeof(int);
                yield return typeof(bool);
                yield return typeof(Vector2);
                yield return typeof(Vector3);
                yield return typeof(Vector4);
                yield return typeof(Color);
                yield return typeof(Texture2D);
                yield return typeof(Material);
                foreach (var e in Enums.Values) yield return e;
            }
        }

        /// <summary>Gradients and curves are text options on the node: ports cannot hold them.</summary>
        public static bool IsTextOption(TextureGraphPin pin) =>
            pin.Type == AgesTexgraphH.AGES_TG_TYPE_GRADIENT || pin.Type == AgesTexgraphH.AGES_TG_TYPE_CURVE;

        public static string DefaultText(TextureGraphPin pin) =>
            pin.Type == AgesTexgraphH.AGES_TG_TYPE_GRADIENT ? ValueText.DefaultGradient : ValueText.DefaultCurve;

        public static Type PortType(TextureGraphPin pin)
        {
            switch (pin.Type)
            {
                case AgesTexgraphH.AGES_TG_TYPE_IMAGE: return typeof(TgImage);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT: return typeof(float);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT2: return typeof(Vector2);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT3: return typeof(Vector3);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT4: return typeof(Vector4);
                case AgesTexgraphH.AGES_TG_TYPE_COLOR: return typeof(Color);
                case AgesTexgraphH.AGES_TG_TYPE_INT: return typeof(int);
                case AgesTexgraphH.AGES_TG_TYPE_BOOL: return typeof(bool);
                case AgesTexgraphH.AGES_TG_TYPE_ENUM: return Enums.TryGetValue(pin.EnumId, out var e) ? e : typeof(int);
                case AgesTexgraphH.AGES_TG_TYPE_GRADIENT: return typeof(Gradient);
                case AgesTexgraphH.AGES_TG_TYPE_CURVE: return typeof(AnimationCurve);
                case AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF: return typeof(Texture2D);
                case AgesTexgraphH.AGES_TG_TYPE_HOST_REF: return typeof(Material);
                default: return typeof(float);
            }
        }

        /// <summary>The library type of a graph parameter (blackboard variable) type; 0 when not supported.</summary>
        public static int LibraryType(Type clr, out uint enumId)
        {
            enumId = 0;
            if (clr == typeof(float)) return AgesTexgraphH.AGES_TG_TYPE_FLOAT;
            if (clr == typeof(Vector2)) return AgesTexgraphH.AGES_TG_TYPE_FLOAT2;
            if (clr == typeof(Vector3)) return AgesTexgraphH.AGES_TG_TYPE_FLOAT3;
            if (clr == typeof(Vector4)) return AgesTexgraphH.AGES_TG_TYPE_FLOAT4;
            if (clr == typeof(Color)) return AgesTexgraphH.AGES_TG_TYPE_COLOR;
            if (clr == typeof(int)) return AgesTexgraphH.AGES_TG_TYPE_INT;
            if (clr == typeof(bool)) return AgesTexgraphH.AGES_TG_TYPE_BOOL;
            if (clr == typeof(Texture2D)) return AgesTexgraphH.AGES_TG_TYPE_IMAGE_REF;
            if (clr != null && clr.IsEnum)
            {
                var attribute = clr.GetCustomAttribute<LibraryEnumAttribute>();
                if (attribute == null) return 0;
                enumId = attribute.Id;
                return AgesTexgraphH.AGES_TG_TYPE_ENUM;
            }
            return 0;
        }

        /// <summary>A pin's catalogue default, as the editor shows it on an unconnected port.</summary>
        public static object DefaultValue(TextureGraphPin pin)
        {
            var d = pin.Default;
            switch (pin.Type)
            {
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT: return d.x;
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT2: return new Vector2(d.x, d.y);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT3: return new Vector3(d.x, d.y, d.z);
                case AgesTexgraphH.AGES_TG_TYPE_FLOAT4: return d;
                case AgesTexgraphH.AGES_TG_TYPE_COLOR: return new Color(d.x, d.y, d.z, d.w);
                case AgesTexgraphH.AGES_TG_TYPE_INT: return Mathf.RoundToInt(d.x);
                case AgesTexgraphH.AGES_TG_TYPE_BOOL: return d.x != 0f;
                case AgesTexgraphH.AGES_TG_TYPE_ENUM:
                    var type = PortType(pin);
                    return type.IsEnum ? Enum.ToObject(type, Mathf.RoundToInt(d.x)) : (object)Mathf.RoundToInt(d.x);
                default: return null;
            }
        }

        /// <summary>A port or variable value as the library's four floats.</summary>
        public static bool ToVector(object value, out Vector4 v)
        {
            v = default;
            switch (value)
            {
                case float f: v = new Vector4(f, 0, 0, 0); return true;
                case int n: v = new Vector4(n, 0, 0, 0); return true;
                case bool b: v = new Vector4(b ? 1 : 0, 0, 0, 0); return true;
                case Vector2 a: v = new Vector4(a.x, a.y, 0, 0); return true;
                case Vector3 a: v = new Vector4(a.x, a.y, a.z, 0); return true;
                case Vector4 a: v = a; return true;
                case Color c: v = new Vector4(c.r, c.g, c.b, c.a); return true;
                case Enum e: v = new Vector4(Convert.ToInt32(e), 0, 0, 0); return true;
                default: return false;
            }
        }
    }
}

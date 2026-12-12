// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Reflection;

namespace Ages.Audiograph.EditorTools
{
    /// <summary>The port type for each library type, and values as the document's text.</summary>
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

        static readonly (int type, Type clr)[] Scalars =
        {
            (AgesAudiographH.AGES_AG_TYPE_AUDIO, typeof(AudioSignal)),
            (AgesAudiographH.AGES_AG_TYPE_TRIGGER, typeof(TriggerSignal)),
            (AgesAudiographH.AGES_AG_TYPE_FLOAT, typeof(float)),
            (AgesAudiographH.AGES_AG_TYPE_INT32, typeof(int)),
            (AgesAudiographH.AGES_AG_TYPE_BOOL, typeof(bool)),
            (AgesAudiographH.AGES_AG_TYPE_TIME, typeof(double)),
            (AgesAudiographH.AGES_AG_TYPE_BUFFER, typeof(AgesAudioBuffer)),
            (AgesAudiographH.AGES_AG_TYPE_STRING, typeof(string)),
        };

        public static IEnumerable<Type> Constants =>
            Scalars.Skip(2).Select(s => s.clr)
                .Concat(new[] { typeof(float[]), typeof(int[]), typeof(bool[]), typeof(double[]) })
                .Concat(Enums.Values);

        public static IEnumerable<Type> Authorable =>
            new[] { typeof(AudioSignal), typeof(TriggerSignal) }.Concat(Constants);

        public static Type PortType(int type, uint enumId)
        {
            bool array = (type & AgesAudiographH.AGES_AG_TYPE_ARRAY) != 0;
            int element = type & ~AgesAudiographH.AGES_AG_TYPE_ARRAY;
            Type clr = null;
            if (element == AgesAudiographH.AGES_AG_TYPE_ENUM)
                clr = Enums.TryGetValue(enumId, out var e) ? e : typeof(int);
            else
                foreach (var s in Scalars)
                    if (s.type == element) clr = s.clr;
            if (clr == null) return typeof(int);
            return array ? clr.MakeArrayType() : clr;
        }

        /// <summary>The library type of a blackboard or constant type, and the enum id for enums.</summary>
        public static int LibraryType(Type clr, out uint enumId)
        {
            enumId = 0;
            if (clr == null) return 0;
            if (clr.IsArray)
            {
                int element = LibraryType(clr.GetElementType(), out enumId);
                return element == 0 ? 0 : element | AgesAudiographH.AGES_AG_TYPE_ARRAY;
            }
            if (clr.IsEnum)
            {
                var attribute = clr.GetCustomAttribute<LibraryEnumAttribute>();
                if (attribute == null) return 0;
                enumId = attribute.Id;
                return AgesAudiographH.AGES_AG_TYPE_ENUM;
            }
            foreach (var s in Scalars)
                if (s.clr == clr) return s.type;
            return 0;
        }

        /// <summary>A vertex's catalogue default, as the editor shows it on an unconnected port.</summary>
        public static object DefaultValue(OpVertexEntry vertex)
        {
            ulong bits = vertex.defaultBits;
            switch (vertex.type)
            {
                case AgesAudiographH.AGES_AG_TYPE_FLOAT: return BitConverter.Int32BitsToSingle(unchecked((int)bits));
                case AgesAudiographH.AGES_AG_TYPE_INT32: return unchecked((int)bits);
                case AgesAudiographH.AGES_AG_TYPE_BOOL: return bits != 0;
                case AgesAudiographH.AGES_AG_TYPE_TIME: return BitConverter.Int64BitsToDouble(unchecked((long)bits));
                case AgesAudiographH.AGES_AG_TYPE_ENUM:
                    var type = PortType(vertex.type, vertex.enumId);
                    return type.IsEnum ? System.Enum.ToObject(type, unchecked((int)bits)) : (object)unchecked((int)bits);
                default: return null;
            }
        }

        /// <summary>A value as document text; false when there is nothing to write.</summary>
        public static bool Format(object value, out string text, out AgesAudioBuffer buffer)
        {
            text = null;
            buffer = null;
            var inv = CultureInfo.InvariantCulture;
            switch (value)
            {
                case null: return false;
                case float f: text = f.ToString("R", inv); return true;
                case double d: text = d.ToString("R", inv); return true;
                case bool b: text = b ? "true" : "false"; return true;
                case int n: text = n.ToString(inv); return true;
                case string s: text = s; return true;
                case System.Enum e: text = Convert.ToInt32(e).ToString(inv); return true;
                case AgesAudioBuffer asset:
                    if (!asset) return false;
                    buffer = asset;
                    return true;
                case Array array:
                    var parts = new List<string>();
                    foreach (var element in array)
                        if (Format(element, out var part, out _)) parts.Add(part);
                    text = string.Join(",", parts);
                    return parts.Count > 0;
                default: return false;
            }
        }
    }

    /// <summary>Marks a generated enum with the library enum (id) it mirrors.</summary>
    [AttributeUsage(AttributeTargets.Enum)]
    internal sealed class LibraryEnumAttribute : Attribute
    {
        public readonly uint Id;
        public LibraryEnumAttribute(uint id) => Id = id;
    }
}

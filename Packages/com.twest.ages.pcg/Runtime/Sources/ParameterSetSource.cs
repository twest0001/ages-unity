// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>A table of named values (one row), such as a biome definition.</summary>
    [AddComponentMenu("AGES/Procedural Graph/Parameter Set Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ParameterSetSource.png")]
    public sealed unsafe class ParameterSetSource : ProceduralSource
    {
        public enum ValueType { Float, Int, Bool, Vector3, Text }

        [Serializable]
        public struct Entry
        {
            [Tooltip("Name of the value.")]
            public string name;
            [Tooltip("Type of the value: float, int, bool, vector, or text.")]
            public ValueType type;
            [Tooltip("Value used for float, int, and bool types.")]
            public float number;
            [Tooltip("Value used for the vector type.")]
            public Vector3 vector;
            [Tooltip("Value used for the text type.")]
            public string text;
        }

        public Entry[] entries = Array.Empty<Entry>();

        public override void Push(PushContext context)
        {
            int n = entries.Length;
            var columns = new NativeArray<AgesPcgAttrColumn>(n, Allocator.Temp);
            var values = new NativeArray<AgesPcgDvec3>(n, Allocator.Temp); // 24 bytes: room for any type here
            var texts = new System.Collections.Generic.List<NativeArray<byte>>();
            var valuePtr = (AgesPcgDvec3*)values.GetUnsafePtr();
            for (int i = 0; i < n; i++)
            {
                var e = entries[i];
                void* slot = valuePtr + i;
                int type;
                uint stride;
                switch (e.type)
                {
                    case ValueType.Int: type = AgesPcgH.AGES_PCG_ATTR_I32; stride = 4; *(int*)slot = Mathf.RoundToInt(e.number); break;
                    case ValueType.Bool: type = AgesPcgH.AGES_PCG_ATTR_BOOL; stride = 4; *(uint*)slot = e.number != 0 ? 1u : 0u; break;
                    case ValueType.Vector3:
                        type = AgesPcgH.AGES_PCG_ATTR_VEC3;
                        stride = 24;
                        *(AgesPcgDvec3*)slot = new AgesPcgDvec3 { x = e.vector.x, y = e.vector.y, z = e.vector.z };
                        break;
                    case ValueType.Text:
                        type = AgesPcgH.AGES_PCG_ATTR_STRING;
                        stride = (uint)sizeof(void*);
                        var utf8 = new NativeArray<byte>(AgesCore.Utf8(e.text ?? ""), Allocator.Temp);
                        texts.Add(utf8);
                        *(void**)slot = utf8.GetUnsafePtr();
                        break;
                    default: type = AgesPcgH.AGES_PCG_ATTR_F32; stride = 4; *(float*)slot = e.number; break;
                }
                columns[i] = new AgesPcgAttrColumn
                {
                    name_id = PcgSystem.RegisterName(e.name),
                    type = type,
                    data = new AgesCview { data = slot, count = 1, stride = stride },
                };
            }
            var desc = new AgesPcgParamsDesc
            {
                size = (uint)sizeof(AgesPcgParamsDesc),
                version = AgesPcgH.AGES_PCG_PARAMS_DESC_VERSION,
                columns = (AgesPcgAttrColumn*)columns.GetUnsafePtr(),
                column_count = (uint)n,
            };
            context.Set(AgesPcgH.AGES_PCG_SOURCE_PARAMS, &desc,
                        context.Transform(-context.Origin, Quaternion.identity, Vector3.one));
            foreach (var t in texts) t.Dispose();
            values.Dispose();
            columns.Dispose();
        }
    }
}

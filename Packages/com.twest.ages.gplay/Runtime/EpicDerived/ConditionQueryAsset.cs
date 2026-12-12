// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/WorldConditions: WorldConditionTypes.h, WorldConditionQuery.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace Ages.Gameplay
{
    public enum ContextValueType { Bool = 1, Int = 2, Float = 3, Vector = 4, Entity = 5, Tags = 6 }

    public enum ConditionKind { TagMatch = 2, Compare = 3, CompareSlots = 4, Host = 5 }

    public enum ConditionOperator { And = 0, Or = 1 }

    public enum Comparison { Less = 1, LessOrEqual = 2, Equal = 3, NotEqual = 4, GreaterOrEqual = 5, Greater = 6 }

    [Serializable]
    public class ContextSlot
    {
        public string name = "value";
        public ContextValueType type = ContextValueType.Int;
        [Tooltip("Persistent values are written once and let results be cached; others are passed to every evaluation.")]
        public bool persistent;
    }

    [Serializable]
    public class Condition
    {
        public ConditionKind kind = ConditionKind.Compare;
        public ConditionOperator op = ConditionOperator.And;
        [Range(0, 3)] public int depth;
        public bool invert;
        public int slotA;
        public int slotB;
        public Comparison comparison = Comparison.Equal;
        public int intValue;
        public float floatValue;
        public string[] tags = new string[0];
        public bool matchAll;
        public bool matchExact;
    }

    /// <summary>A world condition query: context slots and an expression over them.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Condition Query")]
    public class ConditionQueryAsset : GameplayAsset
    {
        public List<ContextSlot> slots = new List<ContextSlot>();
        public List<Condition> conditions = new List<Condition>();

        protected override unsafe byte[] Cook()
        {
            if (slots.Count > AgesGplayH.AGES_GPLAY_MAX_CONTEXT_SLOTS || conditions.Count > AgesGplayH.AGES_GPLAY_MAX_CONDITIONS)
                throw new InvalidOperationException($"{name}: too many slots or conditions");
            var pool = new List<byte>();
            var slotDefs = new List<AgesGplayCondSlotDef>();
            foreach (var s in slots)
            {
                var bytes = Encoding.UTF8.GetBytes(s.name ?? "");
                slotDefs.Add(new AgesGplayCondSlotDef
                {
                    value_type = (uint)s.type,
                    data_type = s.persistent ? AgesGplayDefsH.AGES_GPLAY_COND_SLOT_PERSISTENT : AgesGplayDefsH.AGES_GPLAY_COND_SLOT_DYNAMIC,
                    name_offset = (uint)pool.Count,
                    name_size = (uint)bytes.Length,
                });
                pool.AddRange(bytes);
            }
            var blob = new List<byte>();
            BlobBytes.Add(blob, new AgesGplayCondHeader
            {
                magic = AgesGplayDefsH.AGES_GPLAY_COND_MAGIC,
                version = AgesGplayDefsH.AGES_GPLAY_ASSET_VERSION,
                slot_count = (uint)slots.Count,
                condition_count = (uint)conditions.Count,
                blob_size = (uint)pool.Count,
            });
            foreach (var s in slotDefs) BlobBytes.Add(blob, s);
            foreach (var c in conditions)
            {
                var d = new AgesGplayCondDef
                {
                    kind = (uint)c.kind,
                    op = (uint)c.op,
                    expression_depth = (uint)Mathf.Clamp(c.depth, 0, 3),
                    invert = c.invert ? 1u : 0u,
                    slot_a = (uint)c.slotA,
                    slot_b = (uint)c.slotB,
                    compare_op = (uint)c.comparison,
                };
                if (c.kind == ConditionKind.TagMatch)
                {
                    d.flags = (c.matchAll ? AgesGplayDefsH.AGES_GPLAY_MATCH_ALL : 0u)
                        | (c.matchExact ? AgesGplayDefsH.AGES_GPLAY_MATCH_EXACT : 0u);
                    int n = Mathf.Min(c.tags.Length, 8);
                    for (int i = 0; i < n; i++) d.words[i] = AgesCore.TagId(c.tags[i]);
                    d.tag_count = (uint)n;
                }
                else if (c.kind == ConditionKind.Compare && c.slotA >= 0 && c.slotA < slots.Count)
                {
                    if (slots[c.slotA].type == ContextValueType.Float)
                    {
                        float f = c.floatValue;
                        d.words[0] = *(uint*)&f;
                    }
                    else d.words[0] = unchecked((uint)c.intValue);
                }
                BlobBytes.Add(blob, d);
            }
            blob.AddRange(pool);
            while (blob.Count % 4 != 0) blob.Add(0);
            return BlobBytes.Finish(blob);
        }
    }
}

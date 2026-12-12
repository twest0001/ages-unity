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
        [Tooltip("Slot name that conditions refer to.")]
        public string name = "value";
        [Tooltip("Type of value the slot holds.")]
        public ContextValueType type = ContextValueType.Int;
        [Tooltip("Persistent values are written once and let results be cached; others are passed to every evaluation.")]
        public bool persistent;
    }

    [Serializable]
    public class Condition
    {
        [Tooltip("What the condition checks: tag match, a compare against a value, a compare between two slots, or a host check.")]
        public ConditionKind kind = ConditionKind.Compare;
        [Tooltip("How this condition combines with the one before it at the same depth: And or Or.")]
        public ConditionOperator op = ConditionOperator.And;
        [Tooltip("Nesting depth of the condition in the expression, 0 to 3; deeper conditions group together.")]
        [Range(0, 3)] public int depth;
        [Tooltip("Flip the result: the condition passes when its check fails.")]
        public bool invert;
        [Tooltip("Index of the first slot the condition reads.")]
        public int slotA;
        [Tooltip("Index of the second slot, for conditions that compare two slots.")]
        public int slotB;
        [Tooltip("How the slot value is compared with the value to check against.")]
        public Comparison comparison = Comparison.Equal;
        [Tooltip("Whole number the slot is compared against, for bool and int slots.")]
        public int intValue;
        [Tooltip("Number the slot is compared against, for float slots.")]
        public float floatValue;
        [Tooltip("Tags the slot's tags are matched against, for tag conditions.")]
        public string[] tags = new string[0];
        [Tooltip("Tag match: every listed tag must be present; off needs only one.")]
        public bool matchAll;
        [Tooltip("Tag match: parent tags do not count, only the exact tags listed.")]
        public bool matchExact;
    }

    /// <summary>A world condition query: context slots and an expression over them.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Condition Query")]
    [UnityEngine.Icon("Packages/com.twest.ages.gplay/Editor/Icons/AgesGplayAsset.png")]
    public class ConditionQueryAsset : GameplayAsset
    {
        [Tooltip("Named values passed in when the query is evaluated.")]
        public List<ContextSlot> slots = new List<ContextSlot>();
        [Tooltip("Checks that make up the query, combined by their operators and depths.")]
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

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    public enum BoundKind { None = 0, Constant = 1, Attribute = 2 }

    [Serializable]
    public struct AttributeBound
    {
        [Tooltip("How the limit is defined: none, a fixed number, or another attribute's value.")]
        public BoundKind kind;
        [Tooltip("The fixed number used when the limit is a constant.")]
        public float value;
        [AttributeName] public string attribute;

        public static AttributeBound Const(float v) => new AttributeBound { kind = BoundKind.Constant, value = v };
        public static AttributeBound Of(string a) => new AttributeBound { kind = BoundKind.Attribute, attribute = a };
    }

    /// <summary>The attributes an actor has, their defaults and clamps, and the rules for meta attributes.</summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Attribute Schema")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AttributeSchema.png")]
    public sealed class AttributeSchema : AbilityAsset
    {
        [Serializable]
        public struct Attribute
        {
            [Tooltip("Attribute name used by effects and abilities to refer to this attribute.")]
            public string name;
            [Tooltip("Evaluated at the actor's level when it is created.")]
            public Scalable defaultValue;
            [Tooltip("Lowest value the attribute can reach.")]
            public AttributeBound min;
            [Tooltip("Highest value the attribute can reach.")]
            public AttributeBound max;
            [Tooltip("Sent to every peer.")] public bool replicated;
            [Tooltip("Sent to the owning client only.")] public bool ownerOnly;
            [Tooltip("Transient: effects write it, meta rules consume it, then it returns to 0.")] public bool meta;
        }

        [Serializable]
        public struct MetaRule
        {
            [AttributeName] public string metaAttribute;
            [Tooltip("Simple rule: target += scale × meta.")]
            [AttributeName] public string targetAttribute;
            [Tooltip("Multiplier applied to the meta attribute before it is added to the target.")]
            public float scale;
            [Tooltip("Or a meta-rule formula (then target and scale are ignored).")]
            public CalcFormula formula;
        }

        public List<Attribute> attributes = new List<Attribute>();
        public List<MetaRule> metaRules = new List<MetaRule>();

        public override int Kind => AgesAbilityH.AGES_AB_ASSET_SCHEMA;

        public int IndexOf(string attribute) => attributes.FindIndex(a => a.name == attribute);

        public override void Dependencies(ICollection<AbilityAsset> into)
        {
            foreach (var a in attributes) a.defaultValue.Dependencies(into);
            foreach (var r in metaRules)
                if (r.formula != null) into.Add(r.formula);
        }

        protected override unsafe byte[] CookBlob()
        {
            if (attributes.Count == 0) throw new InvalidOperationException("the schema has no attributes");
            var names = new HashSet<uint>();
            var defs = new List<AgesAbAttrDef>();
            foreach (var a in attributes)
            {
                if (string.IsNullOrEmpty(a.name)) throw new InvalidOperationException($"attributes[{attributes.IndexOf(a)}].name: an attribute has no name");
                if (!names.Add(AgesCore.NameId(a.name))) throw new InvalidOperationException($"attributes[{attributes.LastIndexOf(a)}].name: attribute '{a.name}' is listed twice");
                var d = new AgesAbAttrDef
                {
                    id = AgesCore.NameId(a.name),
                    flags = (a.replicated ? AgesAbilityH.AGES_AB_ATTR_REPLICATED : 0) |
                            (a.ownerOnly ? AgesAbilityH.AGES_AB_ATTR_OWNER_ONLY : 0) |
                            (a.meta ? AgesAbilityH.AGES_AB_ATTR_META : 0),
                    default_value = a.defaultValue.Cook(),
                };
                Bound(a.min, out d.min_kind, out d.min_attribute, out d.min_value);
                Bound(a.max, out d.max_kind, out d.max_attribute, out d.max_value);
                defs.Add(d);
            }
            var rules = new List<AgesAbMetaRule>();
            foreach (var r in metaRules)
                rules.Add(new AgesAbMetaRule
                {
                    meta_attribute = AgesCore.NameId(r.metaAttribute),
                    target_attribute = r.formula != null ? 0 : AgesCore.NameId(r.targetAttribute),
                    scale = r.scale,
                    calc = r.formula != null ? r.formula.Id : 0,
                });
            var writer = new BlobWriter(sizeof(AgesAbSchema));
            var schema = new AgesAbSchema { attributes = writer.Add(defs), meta_rules = writer.Add(rules) };
            return writer.Finish(ref schema, Kind, AgesAbilityH.AGES_AB_SCHEMA_VERSION, Id);
        }

        static void Bound(in AttributeBound b, out int kind, out uint attribute, out float value)
        {
            kind = (int)b.kind;
            attribute = b.kind == BoundKind.Attribute ? AgesCore.NameId(b.attribute) : 0;
            value = b.kind == BoundKind.Constant ? b.value : 0;
        }
    }
}

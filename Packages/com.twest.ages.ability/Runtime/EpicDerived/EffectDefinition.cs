// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h and GameplayEffectComponents/*.h
//           (policy names and values, the fields of UGameplayEffect and its components, magnitude kinds)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    public enum DurationPolicy { Instant = 0, Infinite = 1, [InspectorName("Has duration")] HasDuration = 2 }
    public enum ModOp
    {
        [InspectorName("Add")] AddBase = 0,
        [InspectorName("Multiply (additive)")] MultiplyAdditive = 1,
        [InspectorName("Divide (additive)")] DivideAdditive = 2,
        Override = 3,
        [InspectorName("Multiply (compound)")] MultiplyCompound = 4,
        [InspectorName("Add after multiply")] AddFinal = 5,
    }
    public enum MagnitudeKind { Scalable = 0, [InspectorName("Attribute based")] AttributeBased = 1, [InspectorName("Calc formula")] Custom = 2, [InspectorName("Set by caller")] SetByCaller = 3 }
    public enum AttributeCalc { Magnitude = 0, Base = 1, Bonus = 2, [InspectorName("Up to channel")] UpToChannel = 3 }
    public enum CaptureSource { Source = 0, Target = 1 }
    public enum PeriodInhibitionPolicy { [InspectorName("Keep phase")] NeverReset = 0, [InspectorName("Restart period")] ResetPeriod = 1, [InspectorName("Execute and restart")] ExecuteAndReset = 2 }
    public enum StackingType { None = 0, [InspectorName("One stack per source")] BySource = 1, [InspectorName("One stack per target")] ByTarget = 2 }
    public enum StackDurationPolicy { [InspectorName("Refresh on apply")] Refresh = 0, [InspectorName("Never refresh")] NeverRefresh = 1, Extend = 2 }
    public enum StackPeriodPolicy { [InspectorName("Reset on apply")] Reset = 0, [InspectorName("Never reset")] NeverReset = 1 }
    public enum StackExpirationPolicy { [InspectorName("Clear whole stack")] ClearAll = 0, [InspectorName("Remove one and refresh")] RemoveOneAndRefresh = 1, [InspectorName("Refresh duration")] Refresh = 2 }
    public enum CancelMode { [InspectorName("On application")] OnApplication = 0, [InspectorName("On execution")] OnExecution = 1 }
    public enum GrantedEffectRemoval { [InspectorName("Own lifetime")] OwnLifetime = 0, [InspectorName("Remove when this ends")] RemoveOnEnd = 1 }
    public enum GrantedAbilityRemoval { [InspectorName("Cancel immediately")] CancelImmediately = 0, [InspectorName("Remove when it ends")] RemoveOnEnd = 1, [InspectorName("Do nothing")] DoNothing = 2 }
    public enum TagMatch { [InspectorName("Has any of")] Any = 0, [InspectorName("Has all of")] All = 1, [InspectorName("Has none of")] None = 2 }

    /// <summary>A one-expression tag query. Empty means "not used".</summary>
    [Serializable]
    public struct TagQueryDef
    {
        [Tooltip("Whether the actor must have any, all, or none of the listed tags.")]
        public TagMatch match;
        [Tooltip("Tags the query compares against the actor's tags.")]
        public TagContainer tags;
        public bool IsEmpty => tags == null || tags.Count == 0;
    }

    [Serializable]
    public sealed class TagReqs
    {
        [Tooltip("The owner has all of these.")] public TagContainer require = new TagContainer();
        [Tooltip("The owner has none of these.")] public TagContainer ignore = new TagContainer();
        public TagQueryDef query = new TagQueryDef { tags = new TagContainer() };
    }

    [Serializable]
    public sealed class Magnitude
    {
        [Tooltip("How the magnitude is calculated: fixed value, from an attribute, a curve, caller-set, or a custom formula.")]
        public MagnitudeKind kind;
        [Tooltip("The value (scalable).")] public Scalable value;
        [Tooltip("coefficient × (captured + pre-add) + post-add")] public Scalable coefficient = 1f;
        [Tooltip("Amount added to the captured value before the coefficient is applied.")]
        public Scalable preAdd;
        [Tooltip("Amount added after the coefficient is applied.")]
        public Scalable postAdd;
        [AttributeName] public string attribute;
        [Tooltip("Whether the attribute is read from the source or the target of the effect.")]
        public CaptureSource captureSource;
        [Tooltip("Capture when the effect is created instead of following the attribute.")] public bool snapshot;
        [Tooltip("Which value of the attribute is read: final, base, bonus, or up to a channel.")]
        public AttributeCalc attributeCalc;
        [Range(0, 9)] public int finalChannel;
        [Tooltip("Optional curve applied to the captured value.")] public string lookupRow;
        [Tooltip("Curve table the lookup row is read from.")]
        public CurveTable lookupTable;
        [Ages.EditorKit.AgesTag] public string setByCallerTag;
        [Tooltip("Only count the captured attribute when the source has these tags.")]
        public TagContainer sourceTagFilter = new TagContainer();
        [Tooltip("Only count the captured attribute when the target has these tags.")]
        public TagContainer targetTagFilter = new TagContainer();
        [Tooltip("Custom formula that calculates the magnitude.")]
        public CalcFormula formula;

        public Magnitude() { }
        public Magnitude(float v) => value = v;
        public static implicit operator Magnitude(float v) => new Magnitude(v);

        public void Dependencies(ICollection<AbilityAsset> into)
        {
            value.Dependencies(into);
            coefficient.Dependencies(into);
            preAdd.Dependencies(into);
            postAdd.Dependencies(into);
            if (lookupTable != null) into.Add(lookupTable);
            if (kind == MagnitudeKind.Custom && formula != null) into.Add(formula);
        }
    }

    [Serializable]
    public sealed class ModifierDef
    {
        [AttributeName] public string attribute;
        [Tooltip("How the magnitude is combined with the attribute, such as add, multiply, or override.")]
        public ModOp op;
        [Range(0, 9)] public int channel;
        [Tooltip("How much the attribute changes by.")]
        public Magnitude magnitude = new Magnitude(1);
        [Tooltip("Counts only while the source has these tags.")] public TagReqs sourceTags = new TagReqs();
        [Tooltip("Counts only while the target has these tags.")] public TagReqs targetTags = new TagReqs();
    }

    [Serializable]
    public sealed class ConditionalEffectDef
    {
        [Tooltip("Effect applied while the owner of the parent effect meets the tag conditions.")]
        public EffectDefinition effect;
        [Tooltip("Tags the source must have for this effect to apply.")]
        public TagContainer requiredSourceTags = new TagContainer();
        [Tooltip("Whether the applied effect is removed when its parent effect ends or lives on its own.")]
        public GrantedEffectRemoval removal;
        [Tooltip("-1 removes the whole stack.")] public int stacksToRemove = -1;
    }

    [Serializable]
    public sealed class ExecutionDef
    {
        [Tooltip("Custom formula that decides which attributes change and by how much.")]
        public CalcFormula formula;
        [Tooltip("Extra effects applied depending on the formula's result and tags.")]
        public List<ConditionalEffectDef> conditional = new List<ConditionalEffectDef>();
    }

    [Serializable]
    public sealed class CueDef
    {
        [TagFilter("Cue")] public TagContainer tags = new TagContainer();
        [Tooltip("Lowest effect level at which the cue plays.")]
        public float minLevel;
        [Tooltip("Highest effect level at which the cue plays.")]
        public float maxLevel = 1;
        [Tooltip("Empty: the cue magnitude is the effect level.")] [AttributeName] public string magnitudeAttribute;
    }

    [Serializable]
    public sealed class EffectQueryDef
    {
        public TagQueryDef owningTags = new TagQueryDef { tags = new TagContainer() };
        public TagQueryDef effectTags = new TagQueryDef { tags = new TagContainer() };
        public TagQueryDef sourceTags = new TagQueryDef { tags = new TagContainer() };
        [AttributeName] public string modifyingAttribute;
        [Tooltip("Only match effects that modify this attribute.")]
        public EffectDefinition effect;
        public bool IsEmpty => owningTags.IsEmpty && effectTags.IsEmpty && sourceTags.IsEmpty &&
                               string.IsNullOrEmpty(modifyingAttribute) && effect == null;
    }

    [Serializable]
    public sealed class GrantedAbilityDef
    {
        [Tooltip("Ability granted by this effect.")]
        public AbilityDefinition ability;
        [Tooltip("Level the ability is granted at.")]
        public Scalable level = 1f;
        [Tooltip("Input slot number bound to the ability; -1 means no input.")]
        public int inputId = -1;
        [Tooltip("What happens to the ability when the granting effect ends.")]
        public GrantedAbilityRemoval removal;
    }

    /// <summary>What happens to a target: attribute changes, tags, stacking, periods and cues.</summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Effect Definition")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/EffectDefinition.png")]
    public sealed class EffectDefinition : AbilityAsset
    {
        public DurationPolicy duration = DurationPolicy.Instant;
        public Magnitude durationSeconds = new Magnitude(1);
        public bool clampDuration;
        public Magnitude maxDurationSeconds = new Magnitude(0);

        [Tooltip("Seconds between executions; 0 = not periodic.")] public Scalable period;
        public bool executeOnApply;
        public PeriodInhibitionPolicy periodWhenUninhibited;

        public List<ModifierDef> modifiers = new List<ModifierDef>();
        public List<ExecutionDef> executions = new List<ExecutionDef>();

        public StackingType stacking;
        [Tooltip("0 or less: no limit.")] public int stackLimit;
        public StackDurationPolicy stackDuration;
        public StackPeriodPolicy stackPeriod;
        public StackExpirationPolicy stackExpiration;
        [Tooltip("Each stack multiplies the magnitude.")] public bool factorInStackCount = true;
        public bool denyOverflow;
        public bool clearStackOnOverflow;
        public List<EffectDefinition> overflowEffects = new List<EffectDefinition>();

        [Tooltip("1 = always.")] public Scalable chanceToApply = 1f;
        public List<CalcFormula> canApply = new List<CalcFormula>();

        [Tooltip("Tags that describe the effect itself.")] public TagContainer assetTags = new TagContainer();
        [Tooltip("Tags the target has while the effect is active.")] public TagContainer grantedTags = new TagContainer();
        public TagContainer blockedAbilityTags = new TagContainer();
        public TagContainer cancelAbilitiesWithTags = new TagContainer();
        public TagContainer cancelAbilitiesWithoutTags = new TagContainer();
        public CancelMode cancelMode;

        [Tooltip("Needed on the target to apply.")] public TagReqs applicationTags = new TagReqs();
        [Tooltip("While unmet the effect is switched off.")] public TagReqs ongoingTags = new TagReqs();
        [Tooltip("When met the effect is removed.")] public TagReqs removalTags = new TagReqs();

        public List<EffectQueryDef> immunity = new List<EffectQueryDef>();
        public List<EffectQueryDef> removeOther = new List<EffectQueryDef>();
        public List<ConditionalEffectDef> onApplication = new List<ConditionalEffectDef>();
        public List<EffectDefinition> onCompleteAlways = new List<EffectDefinition>();
        public List<EffectDefinition> onCompleteExpired = new List<EffectDefinition>();
        public List<EffectDefinition> onCompleteRemoved = new List<EffectDefinition>();
        public List<GrantedAbilityDef> grantedAbilities = new List<GrantedAbilityDef>();
        public List<CueDef> cues = new List<CueDef>();

        [Tooltip("Cues only when a modifier actually did something.")] public bool cuesNeedModifierSuccess;
        public bool noStackingCues;
        public bool copyDataToConditionalEffects;

        public override int Kind => AgesAbilityH.AGES_AB_ASSET_EFFECT;

        public bool IsPeriodic => period.value > 0;

        public override void Dependencies(ICollection<AbilityAsset> into)
        {
            durationSeconds.Dependencies(into);
            if (clampDuration) maxDurationSeconds.Dependencies(into);
            period.Dependencies(into);
            chanceToApply.Dependencies(into);
            foreach (var m in modifiers) m.magnitude.Dependencies(into);
            foreach (var x in executions)
            {
                Add(into, x.formula);
                foreach (var c in x.conditional) Add(into, c.effect);
            }
            foreach (var c in canApply) Add(into, c);
            foreach (var list in new[] { overflowEffects, onCompleteAlways, onCompleteExpired, onCompleteRemoved })
                foreach (var e in list) Add(into, e);
            foreach (var c in onApplication) Add(into, c.effect);
            foreach (var q in immunity) Add(into, q.effect);
            foreach (var q in removeOther) Add(into, q.effect);
            foreach (var g in grantedAbilities)
            {
                Add(into, g.ability);
                g.level.Dependencies(into);
            }
        }

        static void Add(ICollection<AbilityAsset> into, AbilityAsset a)
        {
            if (a != null) into.Add(a);
        }

        protected override byte[] CookBlob() => EffectCooker.Cook(this);
    }
}

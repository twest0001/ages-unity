// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/GameplayEffect.cpp
//           (the attribute capture and magnitude fields a cooked effect carries)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Collections.Generic;

namespace Ages.Ability
{
    /// <summary>EffectDefinition -> ages_ab_effect_def (ages_ability_defs.h).</summary>
    public static unsafe class EffectCooker
    {
        sealed class Builder
        {
            public readonly BlobWriter Blob = new BlobWriter(sizeof(AgesAbEffectDef));
            public readonly List<AgesAbMagnitude> Magnitudes = new List<AgesAbMagnitude>();
            public string Field = "";   // what is being cooked, for error messages

            public AgesAbSpan Ids(TagContainer c) => Blob.Add(c?.Ids() ?? Array.Empty<uint>());

            public AgesAbSpan Query(in TagQueryDef q) => Blob.AddBytes(TagQueryCooker.Cook(q));

            public AgesAbTagReqs Reqs(TagReqs r) => r == null
                ? default
                : new AgesAbTagReqs { require = Ids(r.require), ignore = Ids(r.ignore), query = Query(r.query) };

            public uint Magnitude(Magnitude m, string field)
            {
                Field = field;
                var c = new AgesAbMagnitude
                {
                    kind = (int)m.kind,
                    scalable = m.value.Cook(),
                    coefficient = m.coefficient.Cook(),
                    pre_add = m.preAdd.Cook(),
                    post_add = m.postAdd.Cook(),
                };
                if (m.kind == MagnitudeKind.AttributeBased)
                {
                    Field = field + ".attribute";
                    if (string.IsNullOrEmpty(m.attribute)) throw new InvalidOperationException("an attribute-based magnitude has no attribute");
                    c.attribute = AgesCore.NameId(m.attribute);
                    c.capture_source = (int)m.captureSource;
                    c.attr_calc = (int)m.attributeCalc;
                    c.final_channel = m.finalChannel;
                    c.flags = m.snapshot ? AgesAbilityDefsH.AGES_AB_MAGF_SNAPSHOT : 0u;
                    c.lookup_curve_row = string.IsNullOrEmpty(m.lookupRow) ? 0 : AgesCore.NameId(m.lookupRow);
                    c.source_tag_filter = Ids(m.sourceTagFilter);
                    c.target_tag_filter = Ids(m.targetTagFilter);
                }
                else if (m.kind == MagnitudeKind.Custom)
                {
                    Field = field + ".formula";
                    c.calc = Ref(m.formula, "the magnitude's calc formula");
                    c.lookup_curve_row = string.IsNullOrEmpty(m.lookupRow) ? 0 : AgesCore.NameId(m.lookupRow);
                }
                else if (m.kind == MagnitudeKind.SetByCaller)
                {
                    Field = field + ".setByCallerTag";
                    c.set_by_caller_tag = AgesTagId.Of(m.setByCallerTag);
                    if (c.set_by_caller_tag == 0) throw new InvalidOperationException("a set-by-caller magnitude has no tag");
                }
                Magnitudes.Add(c);
                return (uint)(Magnitudes.Count - 1);
            }

            public AgesAbSpan Conditionals(List<ConditionalEffectDef> list, string field)
            {
                var items = new List<AgesAbConditionalEffect>();
                foreach (var c in list)
                {
                    Field = $"{field}[{items.Count}].effect";
                    items.Add(new AgesAbConditionalEffect
                    {
                        effect = Ref(c.effect, "a conditional effect"),
                        required_source_tags = Ids(c.requiredSourceTags),
                        removal_policy = (int)c.removal,
                        stack_count_to_remove = c.stacksToRemove,
                    });
                }
                return Blob.Add(items);
            }

            public AgesAbSpan Effects(List<EffectDefinition> list, string what, string field)
            {
                var ids = new List<ulong>();
                foreach (var e in list)
                {
                    Field = $"{field}[{ids.Count}]";
                    ids.Add(Ref(e, what));
                }
                return Blob.Add(ids);
            }

            public AgesAbSpan Queries(List<EffectQueryDef> list, string field)
            {
                var items = new List<AgesAbEffectQuery>();
                foreach (var q in list)
                {
                    Field = $"{field}[{items.Count}]";
                    if (q.IsEmpty) throw new InvalidOperationException("an immunity or remove-other query is empty (it would match nothing)");
                    items.Add(new AgesAbEffectQuery
                    {
                        owning_tag_query = Query(q.owningTags),
                        effect_tag_query = Query(q.effectTags),
                        source_tag_query = Query(q.sourceTags),
                        modifying_attribute = string.IsNullOrEmpty(q.modifyingAttribute) ? 0 : AgesCore.NameId(q.modifyingAttribute),
                        effect_def = q.effect != null ? q.effect.Id : 0,
                    });
                }
                return Blob.Add(items);
            }
        }

        static ulong Ref(AbilityAsset a, string what)
        {
            if (a == null) throw new InvalidOperationException(what + " is not set");
            return a.Id;
        }

        public static byte[] Cook(EffectDefinition e)
        {
            var b = new Builder();
            try { return Cook(e, b); }
            catch (Exception x) when (b.Field != "") { throw new InvalidOperationException($"{b.Field}: {x.Message}", x); }
        }

        static byte[] Cook(EffectDefinition e, Builder b)
        {
            b.Field = "period";
            var period = e.period.Cook();
            b.Field = "chanceToApply";
            var chance = e.chanceToApply.Cook();
            var d = new AgesAbEffectDef
            {
                duration_policy = (int)e.duration,
                flags = (e.executeOnApply ? AgesAbilityDefsH.AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION : 0) |
                        (e.cuesNeedModifierSuccess ? AgesAbilityDefsH.AGES_AB_EFF_REQUIRE_MOD_SUCCESS_FOR_CUES : 0) |
                        (e.noStackingCues ? AgesAbilityDefsH.AGES_AB_EFF_SUPPRESS_STACKING_CUES : 0) |
                        (e.factorInStackCount ? AgesAbilityDefsH.AGES_AB_EFF_FACTOR_IN_STACK_COUNT : 0) |
                        (e.denyOverflow ? AgesAbilityDefsH.AGES_AB_EFF_DENY_OVERFLOW_APPLICATION : 0) |
                        (e.clearStackOnOverflow ? AgesAbilityDefsH.AGES_AB_EFF_CLEAR_STACK_ON_OVERFLOW : 0) |
                        (e.copyDataToConditionalEffects ? AgesAbilityDefsH.AGES_AB_EFF_COPY_DATA_FROM_ORIGINAL_SPEC : 0),
                max_duration_magnitude = AgesAbilityDefsH.AGES_AB_INDEX_NONE,
                period = period,
                period_inhibition_policy = (int)e.periodWhenUninhibited,
                stacking_type = (int)e.stacking,
                stack_limit = e.stackLimit,
                stack_duration_policy = (int)e.stackDuration,
                stack_period_policy = (int)e.stackPeriod,
                stack_expiration_policy = (int)e.stackExpiration,
                chance_to_apply = chance,
                cancel_abilities_mode = (int)e.cancelMode,
            };
            if (e.duration == DurationPolicy.HasDuration)
            {
                d.duration_magnitude = b.Magnitude(e.durationSeconds, "durationSeconds");
                if (e.clampDuration) d.max_duration_magnitude = b.Magnitude(e.maxDurationSeconds, "maxDurationSeconds");
            }
            var modifiers = new List<AgesAbModifier>();
            foreach (var m in e.modifiers)
            {
                string field = $"modifiers[{modifiers.Count}]";
                b.Field = field + ".attribute";
                if (string.IsNullOrEmpty(m.attribute)) throw new InvalidOperationException("a modifier has no attribute");
                modifiers.Add(new AgesAbModifier
                {
                    attribute = AgesCore.NameId(m.attribute),
                    op = (int)m.op,
                    channel = m.channel,
                    magnitude = b.Magnitude(m.magnitude, field + ".magnitude"),
                    source_tags = b.Reqs(m.sourceTags),
                    target_tags = b.Reqs(m.targetTags),
                });
            }
            var executions = new List<AgesAbExecution>();
            foreach (var x in e.executions)
            {
                string field = $"executions[{executions.Count}]";
                b.Field = field + ".formula";
                executions.Add(new AgesAbExecution
                {
                    calc = Ref(x.formula, "an execution formula"),
                    conditional_effects = b.Conditionals(x.conditional, field + ".conditional"),
                });
            }
            var cues = new List<AgesAbEffectCue>();
            foreach (var c in e.cues)
                cues.Add(new AgesAbEffectCue
                {
                    tags = b.Ids(c.tags),
                    min_level = c.minLevel,
                    max_level = c.maxLevel,
                    magnitude_attribute = string.IsNullOrEmpty(c.magnitudeAttribute) ? 0 : AgesCore.NameId(c.magnitudeAttribute),
                });
            var abilities = new List<AgesAbGrantedAbility>();
            foreach (var g in e.grantedAbilities)
            {
                b.Field = $"grantedAbilities[{abilities.Count}].ability";
                abilities.Add(new AgesAbGrantedAbility
                {
                    ability = Ref(g.ability, "a granted ability"),
                    level = g.level.Cook(),
                    input_id = g.inputId,
                    removal_policy = (int)g.removal,
                });
            }
            var canApply = new List<ulong>();
            foreach (var c in e.canApply)
            {
                b.Field = $"canApply[{canApply.Count}]";
                canApply.Add(Ref(c, "a can-apply formula"));
            }
            b.Field = "";

            d.modifiers = b.Blob.Add(modifiers);
            d.executions = b.Blob.Add(executions);
            d.cues = b.Blob.Add(cues);
            d.overflow_effects = b.Effects(e.overflowEffects, "an overflow effect", "overflowEffects");
            d.asset_tags = b.Ids(e.assetTags);
            d.granted_tags = b.Ids(e.grantedTags);
            d.blocked_ability_tags = b.Ids(e.blockedAbilityTags);
            d.cancel_with_tags = b.Ids(e.cancelAbilitiesWithTags);
            d.cancel_without_tags = b.Ids(e.cancelAbilitiesWithoutTags);
            d.application_reqs = b.Reqs(e.applicationTags);
            d.ongoing_reqs = b.Reqs(e.ongoingTags);
            d.removal_reqs = b.Reqs(e.removalTags);
            d.immunity_queries = b.Queries(e.immunity, "immunity");
            d.remove_other_queries = b.Queries(e.removeOther, "removeOther");
            d.on_application_effects = b.Conditionals(e.onApplication, "onApplication");
            d.on_complete_always = b.Effects(e.onCompleteAlways, "an on-complete effect", "onCompleteAlways");
            d.on_complete_normal = b.Effects(e.onCompleteExpired, "an on-expired effect", "onCompleteExpired");
            d.on_complete_prematurely = b.Effects(e.onCompleteRemoved, "an on-removed effect", "onCompleteRemoved");
            d.granted_abilities = b.Blob.Add(abilities);
            d.custom_can_apply = b.Blob.Add(canApply);
            d.magnitudes = b.Blob.Add(b.Magnitudes);
            return b.Blob.Finish(ref d, AgesAbilityH.AGES_AB_ASSET_EFFECT, AgesAbilityDefsH.AGES_AB_EFFECT_VERSION, e.Id);
        }
    }
}

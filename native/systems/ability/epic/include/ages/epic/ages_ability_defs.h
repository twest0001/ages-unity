// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/GameplayEffect.h
//           (UGameplayEffect, FGameplayModifierInfo, FGameplayEffectModifierMagnitude, FGameplayEffectCue,
//            FConditionalGameplayEffect, FGameplayEffectQuery, duration/period/stacking policies);
//           .../Public/GameplayEffectTypes.h (EGameplayModOp, EGameplayModEvaluationChannel, EGameplayCueEvent,
//            FGameplayTagRequirements);
//           .../Public/GameplayEffectComponents/*.h (asset/target tags, block/cancel ability tags, chance to apply,
//            custom can apply, immunity, remove other, target tag requirements, additional effects, abilities);
//           .../Public/GameplayAbilitySpec.h, .../Public/Abilities/GameplayAbility.h,
//           .../Public/Abilities/GameplayAbilityTypes.h, .../Public/Abilities/GameplayAbilityTriggerType.h,
//           .../Public/Abilities/GameplayAbilityTargetTypes.h (ability tags, policies, triggers, generic events)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Cooked effect and ability definitions (asset kinds EFFECT and ABILITY of
 * native/include/ages/ages_ability.h) and every policy value taken from the
 * original. Values match the original enums so imported data maps one to one.
 * Layout rules: as ages_ability.h (spans are byte offsets from the asset start
 * plus element counts; tag lists are uint32 tag ids; query spans are AGTQ
 * blobs from ages_tags_defs.h, count = bytes; effect lists are uint64 ids). */
#ifndef AGES_EPIC_ABILITY_DEFS_H
#define AGES_EPIC_ABILITY_DEFS_H

#include "ages/ages_ability.h"

AGES_BEGIN_C

#define AGES_AB_INDEX_NONE 0xFFFFFFFFu

/* ---- modifier ops (EGameplayModOp) and channels -------------------------- */
#define AGES_AB_MOD_ADD_BASE      0  /* AddBase */
#define AGES_AB_MOD_MUL_ADDITIVE  1  /* MultiplyAdditive */
#define AGES_AB_MOD_DIV_ADDITIVE  2  /* DivideAdditive */
#define AGES_AB_MOD_OVERRIDE      3
#define AGES_AB_MOD_MUL_COMPOUND  4  /* MultiplyCompound */
#define AGES_AB_MOD_ADD_FINAL     5
#define AGES_AB_MOD_OP_COUNT      6
/* Evaluation channels 0..9 (EGameplayModEvaluationChannel); channel n's result is channel n+1's base. */
#define AGES_AB_CHANNEL_COUNT     10

/* ---- magnitudes (EGameplayEffectMagnitudeCalculation etc.) ----------------- */
#define AGES_AB_MAG_SCALABLE      0  /* ScalableFloat */
#define AGES_AB_MAG_ATTRIBUTE     1  /* AttributeBased */
#define AGES_AB_MAG_CUSTOM        2  /* CustomCalculationClass -> calc program */
#define AGES_AB_MAG_SET_BY_CALLER 3
/* EAttributeBasedFloatCalculationType */
#define AGES_AB_ATTRCALC_MAGNITUDE        0  /* AttributeMagnitude: final value */
#define AGES_AB_ATTRCALC_BASE             1  /* AttributeBaseValue */
#define AGES_AB_ATTRCALC_BONUS            2  /* AttributeBonusMagnitude: final - base */
#define AGES_AB_ATTRCALC_UP_TO_CHANNEL    3  /* AttributeMagnitudeEvaluatedUpToChannel */
/* EGameplayEffectAttributeCaptureSource */
#define AGES_AB_CAPTURE_SOURCE 0
#define AGES_AB_CAPTURE_TARGET 1
/* ages_ab_magnitude.flags */
#define AGES_AB_MAGF_SNAPSHOT 1u     /* capture at spec creation, not live */

typedef struct ages_ab_tag_reqs {    /* FGameplayTagRequirements */
    ages_ab_span require;            /* uint32[]: owner has all */
    ages_ab_span ignore;             /* uint32[]: owner has none */
    ages_ab_span query;              /* AGTQ blob; empty = pass */
} ages_ab_tag_reqs;
AGES_ASSERT_SIZE(ages_ab_tag_reqs, 24);

/* FGameplayEffectModifierMagnitude, flattened. Fields used per kind:
 *   SCALABLE       scalable
 *   ATTRIBUTE      coefficient * (lookup(captured) + pre_add) + post_add, where
 *                  lookup is lookup_curve_row(captured) if non-zero;
 *                  attribute, capture_source, flags SNAPSHOT, attr_calc,
 *                  final_channel (UP_TO_CHANNEL), source/target_tag_filter
 *                  (mods counted only if the spec's captured tags have all)
 *   CUSTOM         coefficient * (calc() + pre_add) + post_add, then
 *                  lookup_curve_row on the result if non-zero
 *   SET_BY_CALLER  set_by_caller_tag (missing value: 0, logged) */
typedef struct ages_ab_magnitude {
    int32_t  kind;                   /* AGES_AB_MAG_* */
    uint32_t flags;                  /* AGES_AB_MAGF_* */
    ages_ab_scalable scalable;
    ages_ab_scalable coefficient;
    ages_ab_scalable pre_add;
    ages_ab_scalable post_add;
    uint32_t attribute;
    int32_t  capture_source;         /* AGES_AB_CAPTURE_* */
    int32_t  attr_calc;              /* AGES_AB_ATTRCALC_* */
    int32_t  final_channel;
    uint32_t lookup_curve_row;
    uint32_t set_by_caller_tag;
    ages_ab_span source_tag_filter;  /* uint32[] */
    ages_ab_span target_tag_filter;  /* uint32[] */
    uint64_t calc;                   /* AGES_AB_ASSET_CALC id */
} ages_ab_magnitude;
AGES_ASSERT_SIZE(ages_ab_magnitude, 88);

typedef struct ages_ab_modifier {    /* FGameplayModifierInfo */
    uint32_t attribute;
    int32_t  op;                     /* AGES_AB_MOD_* */
    int32_t  channel;                /* 0..AGES_AB_CHANNEL_COUNT-1 */
    uint32_t magnitude;              /* index into magnitudes */
    ages_ab_tag_reqs source_tags;
    ages_ab_tag_reqs target_tags;
} ages_ab_modifier;
AGES_ASSERT_SIZE(ages_ab_modifier, 64);

/* EGameplayEffectGrantedEffectRemovalPolicy */
#define AGES_AB_GRANTED_EFFECT_OWN_LIFETIME  0 /* GrantedEffectControlsOwnLifetime */
#define AGES_AB_GRANTED_EFFECT_REMOVE_ON_END 1 /* RemoveGrantedEffectOnEnd */
typedef struct ages_ab_conditional_effect { /* FConditionalGameplayEffect */
    uint64_t effect;
    ages_ab_span required_source_tags;      /* uint32[] */
    int32_t  removal_policy;                /* AGES_AB_GRANTED_EFFECT_* */
    int32_t  stack_count_to_remove;         /* -1 = all */
} ages_ab_conditional_effect;
AGES_ASSERT_SIZE(ages_ab_conditional_effect, 24);

/* A custom execution: a calc program that emits modifiers (OUT_MOD) applied to
 * the target's base values, scaled by stack count, then its conditional effects
 * if it ran. */
typedef struct ages_ab_execution {
    uint64_t calc;
    ages_ab_span conditional_effects;       /* ages_ab_conditional_effect[] */
    uint32_t flags;                         /* reserved, 0 */
    uint32_t _pad0;
} ages_ab_execution;
AGES_ASSERT_SIZE(ages_ab_execution, 24);

/* ---- cues (EGameplayCueEvent, FGameplayEffectCue) ------------------------- */
#define AGES_AB_CUE_ON_ACTIVE    0
#define AGES_AB_CUE_WHILE_ACTIVE 1
#define AGES_AB_CUE_EXECUTED     2
#define AGES_AB_CUE_REMOVED      3
typedef struct ages_ab_effect_cue {
    ages_ab_span tags;               /* uint32[] cue tags */
    float    min_level;              /* NormalizedMagnitude = clamp((level - min) / (max - min), 0, 1) */
    float    max_level;
    uint32_t magnitude_attribute;    /* 0: raw magnitude = effect level; else that modifier's magnitude */
    uint32_t flags;                  /* reserved, 0 */
} ages_ab_effect_cue;
AGES_ASSERT_SIZE(ages_ab_effect_cue, 24);

/* ---- effect queries (FGameplayEffectQuery; EffectSource and custom delegates not ported) */
typedef struct ages_ab_effect_query {
    ages_ab_span owning_tag_query;           /* AGTQ vs asset + granted tags */
    ages_ab_span effect_tag_query;           /* AGTQ vs asset tags */
    ages_ab_span source_tag_query;           /* AGTQ vs the spec's captured source tags */
    ages_ab_span source_aggregate_tag_query; /* AGTQ vs source actor + spec tags */
    uint32_t modifying_attribute;            /* 0 = any */
    uint32_t _pad0;
    uint64_t effect_def;                     /* 0 = any */
} ages_ab_effect_query;
AGES_ASSERT_SIZE(ages_ab_effect_query, 48);

/* ---- granted abilities (FGameplayAbilitySpecConfig) ------------------------ */
/* EGameplayEffectGrantedAbilityRemovePolicy */
#define AGES_AB_GRANTED_ABILITY_CANCEL_IMMEDIATELY 0
#define AGES_AB_GRANTED_ABILITY_REMOVE_ON_END      1
#define AGES_AB_GRANTED_ABILITY_DO_NOTHING         2
typedef struct ages_ab_granted_ability {
    uint64_t ability;
    ages_ab_scalable level;
    int32_t  input_id;               /* -1 none */
    int32_t  removal_policy;         /* AGES_AB_GRANTED_ABILITY_* */
} ages_ab_granted_ability;
AGES_ASSERT_SIZE(ages_ab_granted_ability, 24);

/* ---- effect definition ------------------------------------------------------ */
/* EGameplayEffectDurationType */
#define AGES_AB_DURATION_INSTANT  0
#define AGES_AB_DURATION_INFINITE 1
#define AGES_AB_DURATION_HAS      2  /* HasDuration */
/* EGameplayEffectPeriodInhibitionRemovedPolicy */
#define AGES_AB_PERIOD_INHIBIT_NEVER_RESET           0
#define AGES_AB_PERIOD_INHIBIT_RESET_PERIOD          1
#define AGES_AB_PERIOD_INHIBIT_EXECUTE_AND_RESET     2
/* EGameplayEffectStackingType */
#define AGES_AB_STACK_NONE      0
#define AGES_AB_STACK_BY_SOURCE 1   /* AggregateBySource: one stack per instigator */
#define AGES_AB_STACK_BY_TARGET 2   /* AggregateByTarget */
/* EGameplayEffectStackingDurationPolicy */
#define AGES_AB_STACK_DURATION_REFRESH       0 /* RefreshOnSuccessfulApplication */
#define AGES_AB_STACK_DURATION_NEVER_REFRESH 1
#define AGES_AB_STACK_DURATION_EXTEND        2 /* ExtendDuration */
/* EGameplayEffectStackingPeriodPolicy */
#define AGES_AB_STACK_PERIOD_RESET       0 /* ResetOnSuccessfulApplication */
#define AGES_AB_STACK_PERIOD_NEVER_RESET 1
/* EGameplayEffectStackingExpirationPolicy */
#define AGES_AB_STACK_EXPIRE_CLEAR_ALL              0 /* ClearEntireStack */
#define AGES_AB_STACK_EXPIRE_REMOVE_ONE_AND_REFRESH 1 /* RemoveSingleStackAndRefreshDuration */
#define AGES_AB_STACK_EXPIRE_REFRESH                2 /* RefreshDuration */
/* ECancelAbilityTagsGameplayEffectComponentMode */
#define AGES_AB_CANCEL_ON_APPLICATION 0
#define AGES_AB_CANCEL_ON_EXECUTION   1

/* ages_ab_effect_def.flags */
#define AGES_AB_EFF_EXECUTE_PERIOD_ON_APPLICATION 0x01u /* bExecutePeriodicEffectOnApplication */
#define AGES_AB_EFF_REQUIRE_MOD_SUCCESS_FOR_CUES  0x02u /* bRequireModifierSuccessToTriggerCues */
#define AGES_AB_EFF_SUPPRESS_STACKING_CUES        0x04u /* bSuppressStackingCues */
#define AGES_AB_EFF_FACTOR_IN_STACK_COUNT         0x08u /* bFactorInStackCount (original default: on) */
#define AGES_AB_EFF_DENY_OVERFLOW_APPLICATION     0x10u /* bDenyOverflowApplication */
#define AGES_AB_EFF_CLEAR_STACK_ON_OVERFLOW       0x20u /* bClearStackOnOverflow */
#define AGES_AB_EFF_COPY_DATA_FROM_ORIGINAL_SPEC  0x40u /* bOnApplicationCopyDataFromOriginalSpec */

#define AGES_AB_EFFECT_VERSION 1u
typedef struct ages_ab_effect_def {
    ages_ab_asset_header header;            /* kind EFFECT, version AGES_AB_EFFECT_VERSION */
    int32_t  duration_policy;               /* AGES_AB_DURATION_* */
    uint32_t flags;                         /* AGES_AB_EFF_* */
    uint32_t duration_magnitude;            /* index into magnitudes (HAS only) */
    uint32_t max_duration_magnitude;        /* index or AGES_AB_INDEX_NONE (MaxDurationMagnitude) */
    ages_ab_scalable period;                /* 0 = not periodic */
    int32_t  period_inhibition_policy;      /* AGES_AB_PERIOD_INHIBIT_* */
    int32_t  stacking_type;                 /* AGES_AB_STACK_* */
    int32_t  stack_limit;                   /* <= 0 unlimited */
    int32_t  stack_duration_policy;         /* AGES_AB_STACK_DURATION_* */
    int32_t  stack_period_policy;           /* AGES_AB_STACK_PERIOD_* */
    int32_t  stack_expiration_policy;       /* AGES_AB_STACK_EXPIRE_* */
    ages_ab_scalable chance_to_apply;       /* 1 = always (no roll) */
    int32_t  cancel_abilities_mode;         /* AGES_AB_CANCEL_* */
    uint32_t _pad0;

    ages_ab_span magnitudes;                /* ages_ab_magnitude[] */
    ages_ab_span modifiers;                 /* ages_ab_modifier[] */
    ages_ab_span executions;                /* ages_ab_execution[] */
    ages_ab_span cues;                      /* ages_ab_effect_cue[] */
    ages_ab_span overflow_effects;          /* uint64[] */
    ages_ab_span asset_tags;                /* uint32[] (AssetTags component) */
    ages_ab_span granted_tags;              /* uint32[] (TargetTags component) */
    ages_ab_span blocked_ability_tags;      /* uint32[] (BlockAbilityTags component) */
    ages_ab_span cancel_with_tags;          /* uint32[] (CancelAbilityTags component) */
    ages_ab_span cancel_without_tags;       /* uint32[] */
    ages_ab_tag_reqs application_reqs;      /* TargetTagRequirements: to apply */
    ages_ab_tag_reqs ongoing_reqs;          /* while unmet the effect is inhibited */
    ages_ab_tag_reqs removal_reqs;          /* when met the effect is removed (empty = never) */
    ages_ab_span immunity_queries;          /* ages_ab_effect_query[] */
    ages_ab_span remove_other_queries;      /* ages_ab_effect_query[] */
    ages_ab_span on_application_effects;    /* ages_ab_conditional_effect[] */
    ages_ab_span on_complete_always;        /* uint64[] */
    ages_ab_span on_complete_normal;        /* uint64[] */
    ages_ab_span on_complete_prematurely;   /* uint64[] */
    ages_ab_span granted_abilities;         /* ages_ab_granted_ability[] */
    ages_ab_span custom_can_apply;          /* uint64[] calc ids; all must return non-zero */
} ages_ab_effect_def;
AGES_ASSERT_SIZE(ages_ab_effect_def, 312);

/* ---- ability definition ---------------------------------------------------- */
/* EGameplayAbilityInstancingPolicy (NonInstanced is deprecated and rejected) */
#define AGES_AB_INSTANCE_PER_ACTOR     1
#define AGES_AB_INSTANCE_PER_EXECUTION 2
/* EGameplayAbilityNetExecutionPolicy */
#define AGES_AB_NETEXEC_LOCAL_PREDICTED  0
#define AGES_AB_NETEXEC_LOCAL_ONLY       1
#define AGES_AB_NETEXEC_SERVER_INITIATED 2
#define AGES_AB_NETEXEC_SERVER_ONLY      3
/* EGameplayAbilityNetSecurityPolicy */
#define AGES_AB_NETSEC_CLIENT_OR_SERVER          0
#define AGES_AB_NETSEC_SERVER_ONLY_EXECUTION     1
#define AGES_AB_NETSEC_SERVER_ONLY_TERMINATION   2
#define AGES_AB_NETSEC_SERVER_ONLY               3
/* EGameplayAbilityReplicationPolicy */
#define AGES_AB_REPLICATE_NO  0
#define AGES_AB_REPLICATE_YES 1
/* EGameplayAbilityTriggerSource */
#define AGES_AB_TRIGGER_GAMEPLAY_EVENT    0
#define AGES_AB_TRIGGER_OWNED_TAG_ADDED   1
#define AGES_AB_TRIGGER_OWNED_TAG_PRESENT 2 /* activates on add, cancels on remove */
/* EGameplayAbilityActivationMode */
#define AGES_AB_ACTMODE_AUTHORITY     0
#define AGES_AB_ACTMODE_NON_AUTHORITY 1
#define AGES_AB_ACTMODE_PREDICTING    2
#define AGES_AB_ACTMODE_CONFIRMED     3
/* EAbilityGenericReplicatedEvent (AGES_AB_MSG_GENERIC i0) */
#define AGES_AB_GENERIC_CONFIRM            0
#define AGES_AB_GENERIC_CANCEL             1
#define AGES_AB_GENERIC_INPUT_PRESSED      2
#define AGES_AB_GENERIC_INPUT_RELEASED     3
#define AGES_AB_GENERIC_SIGNAL_FROM_CLIENT 4
#define AGES_AB_GENERIC_SIGNAL_FROM_SERVER 5

typedef struct ages_ab_trigger {     /* FAbilityTriggerData */
    uint32_t tag;
    int32_t  source;                 /* AGES_AB_TRIGGER_* */
} ages_ab_trigger;
AGES_ASSERT_SIZE(ages_ab_trigger, 8);

/* Built-in behaviour (AGES addition, no original counterpart): effects applied
 * when the activation starts, for abilities with no host-side script. */
#define AGES_AB_TARGET_SELF         0
#define AGES_AB_TARGET_EVENT_TARGET 1  /* the trigger event's target, else self */
#define AGES_AB_TARGET_EVENT_INSTIGATOR 2
typedef struct ages_ab_ability_effect {
    uint64_t effect;
    int32_t  target;                 /* AGES_AB_TARGET_* */
    uint32_t flags;                  /* reserved, 0 */
} ages_ab_ability_effect;
AGES_ASSERT_SIZE(ages_ab_ability_effect, 16);

/* ages_ab_ability_def.flags */
#define AGES_AB_ABL_RETRIGGER                       0x01u /* bRetriggerInstancedAbility */
#define AGES_AB_ABL_SERVER_RESPECTS_REMOTE_CANCEL   0x02u /* bServerRespectsRemoteAbilityCancellation */
#define AGES_AB_ABL_ACTIVATE_ON_GRANTED             0x04u /* passive: activate when granted */
#define AGES_AB_ABL_AUTO_COMMIT                     0x08u /* AGES: commit right after activation */
#define AGES_AB_ABL_AUTO_END                        0x10u /* AGES: end after auto_end_delay seconds */

#define AGES_AB_ABILITY_VERSION 1u
typedef struct ages_ab_ability_def {
    ages_ab_asset_header header;     /* kind ABILITY, version AGES_AB_ABILITY_VERSION */
    int32_t  instancing;             /* AGES_AB_INSTANCE_* */
    int32_t  net_execution;          /* AGES_AB_NETEXEC_* */
    int32_t  net_security;           /* AGES_AB_NETSEC_* */
    int32_t  replication;            /* AGES_AB_REPLICATE_* */
    uint32_t flags;                  /* AGES_AB_ABL_* */
    float    auto_end_delay;         /* seconds; 0 = end in the same frame */
    uint64_t cost_effect;            /* 0 none; instant effect whose ADD_BASE mods are the cost */
    uint64_t cooldown_effect;        /* 0 none; duration effect whose granted tags are the cooldown */
    uint64_t host_behaviour;         /* opaque id of the host script (e.g. a type hash); 0 none */
    ages_ab_span asset_tags;                 /* AbilityTags / AssetTags */
    ages_ab_span cancel_abilities_with_tags;
    ages_ab_span block_abilities_with_tags;
    ages_ab_span activation_owned_tags;
    ages_ab_span activation_required_tags;
    ages_ab_span activation_blocked_tags;
    ages_ab_span source_required_tags;
    ages_ab_span source_blocked_tags;
    ages_ab_span target_required_tags;
    ages_ab_span target_blocked_tags;
    ages_ab_span triggers;           /* ages_ab_trigger[] */
    ages_ab_span on_activate_effects;/* ages_ab_ability_effect[] */
} ages_ab_ability_def;
AGES_ASSERT_SIZE(ages_ab_ability_def, 176);

AGES_END_C

#endif /* AGES_EPIC_ABILITY_DEFS_H */

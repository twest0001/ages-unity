// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/Abilities/GameplayAbility.h
//           (the policies and tag lists a cooked ability carries)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Collections.Generic;

namespace Ages.Ability
{
    /// <summary>AbilityDefinition -> ages_ab_ability_def (ages_ability_defs.h).</summary>
    public static unsafe class AbilityCooker
    {
        public static byte[] Cook(AbilityDefinition a)
        {
            var blob = new BlobWriter(sizeof(AgesAbAbilityDef));
            AgesAbSpan Ids(TagContainer c) => blob.Add(c?.Ids() ?? Array.Empty<uint>());

            var triggers = new List<AgesAbTrigger>();
            foreach (var t in a.triggers)
            {
                if (string.IsNullOrEmpty(t.tag)) throw new InvalidOperationException($"triggers[{triggers.Count}].tag: a trigger has no tag");
                triggers.Add(new AgesAbTrigger { tag = AgesTagId.Of(t.tag), source = (int)t.source });
            }
            var effects = new List<AgesAbAbilityEffect>();
            foreach (var e in a.onActivate)
            {
                if (e.effect == null) throw new InvalidOperationException($"onActivate[{effects.Count}].effect: an on-activate effect is not set");
                effects.Add(new AgesAbAbilityEffect { effect = e.effect.Id, target = (int)e.target });
            }
            var d = new AgesAbAbilityDef
            {
                instancing = (int)a.instancing,
                net_execution = (int)a.netExecution,
                net_security = (int)a.netSecurity,
                replication = a.replicated ? AgesAbilityDefsH.AGES_AB_REPLICATE_YES : AgesAbilityDefsH.AGES_AB_REPLICATE_NO,
                flags = (a.retrigger ? AgesAbilityDefsH.AGES_AB_ABL_RETRIGGER : 0) |
                        (a.serverRespectsRemoteCancel ? AgesAbilityDefsH.AGES_AB_ABL_SERVER_RESPECTS_REMOTE_CANCEL : 0) |
                        (a.activateOnGranted ? AgesAbilityDefsH.AGES_AB_ABL_ACTIVATE_ON_GRANTED : 0) |
                        (a.autoCommit ? AgesAbilityDefsH.AGES_AB_ABL_AUTO_COMMIT : 0) |
                        (a.autoEnd ? AgesAbilityDefsH.AGES_AB_ABL_AUTO_END : 0),
                auto_end_delay = a.autoEndDelay,
                cost_effect = a.cost != null ? a.cost.Id : 0,
                cooldown_effect = a.cooldown != null ? a.cooldown.Id : 0,
                host_behaviour = a.behaviour != null ? AssetIds.FromName(a.behaviour.GetType().FullName) : 0,
            };
            d.asset_tags = Ids(a.abilityTags);
            d.cancel_abilities_with_tags = Ids(a.cancelAbilitiesWithTags);
            d.block_abilities_with_tags = Ids(a.blockAbilitiesWithTags);
            d.activation_owned_tags = Ids(a.ownedTags);
            d.activation_required_tags = Ids(a.requiredTags);
            d.activation_blocked_tags = Ids(a.blockedTags);
            d.source_required_tags = Ids(a.sourceRequiredTags);
            d.source_blocked_tags = Ids(a.sourceBlockedTags);
            d.target_required_tags = Ids(a.targetRequiredTags);
            d.target_blocked_tags = Ids(a.targetBlockedTags);
            d.triggers = blob.Add(triggers);
            d.on_activate_effects = blob.Add(effects);
            return blob.Finish(ref d, AgesAbilityH.AGES_AB_ASSET_ABILITY, AgesAbilityDefsH.AGES_AB_ABILITY_VERSION, a.Id);
        }
    }
}

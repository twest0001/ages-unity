// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Public/Abilities/GameplayAbility.h,
//           GameplayAbilityTypes.h, GameplayAbilityTriggerType.h (ability policies, tag lists, triggers)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    public enum Instancing { [InspectorName("One per actor")] PerActor = 1, [InspectorName("One per activation")] PerExecution = 2 }
    public enum NetExecution { [InspectorName("Local predicted")] LocalPredicted = 0, [InspectorName("Local only")] LocalOnly = 1, [InspectorName("Server initiated")] ServerInitiated = 2, [InspectorName("Server only")] ServerOnly = 3 }
    public enum NetSecurity { [InspectorName("Client or server")] ClientOrServer = 0, [InspectorName("Server only execution")] ServerOnlyExecution = 1, [InspectorName("Server only termination")] ServerOnlyTermination = 2, [InspectorName("Server only")] ServerOnly = 3 }
    public enum TriggerSource { [InspectorName("Gameplay event")] GameplayEvent = 0, [InspectorName("Owned tag added")] OwnedTagAdded = 1, [InspectorName("Owned tag present")] OwnedTagPresent = 2 }
    public enum AbilityTarget { Self = 0, [InspectorName("Event target")] EventTarget = 1, [InspectorName("Event instigator")] EventInstigator = 2 }

    [Serializable]
    public struct TriggerDef
    {
        [Ages.EditorKit.AgesTag] public string tag;
        [Tooltip("What causes the trigger to fire: a gameplay event, or an owned tag being added or present.")]
        public TriggerSource source;
    }

    [Serializable]
    public struct ActivateEffectDef
    {
        [Tooltip("Effect applied when the ability activates.")]
        public EffectDefinition effect;
        [Tooltip("Who receives the effect: the owner, the event target, or the event instigator.")]
        public AbilityTarget target;
    }

    /// <summary>What an actor can do: policies, tags, cost, cooldown, triggers and an optional script.</summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Ability Definition")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AbilityDefinition.png")]
    public sealed class AbilityDefinition : AbilityAsset
    {
        public Instancing instancing = Instancing.PerActor;
        public NetExecution netExecution = NetExecution.LocalPredicted;
        public NetSecurity netSecurity = NetSecurity.ClientOrServer;
        public bool replicated;
        [Tooltip("Activating again ends the running one and starts over.")] public bool retrigger;
        public bool serverRespectsRemoteCancel;
        [Tooltip("Activate as soon as the ability is granted (passives).")] public bool activateOnGranted;
        [Tooltip("Pay cost and start the cooldown right after activating.")] public bool autoCommit;
        [Tooltip("End after the delay below.")] public bool autoEnd;
        [Min(0)] public float autoEndDelay;

        [Tooltip("An instant effect whose Add modifiers are the cost.")] public EffectDefinition cost;
        [Tooltip("A duration effect whose granted tags are the cooldown.")] public EffectDefinition cooldown;

        [Tooltip("Script that runs while the ability is active; none is needed for simple abilities.")]
        [SerializeReference] public AbilityBehaviour behaviour;

        public TagContainer abilityTags = new TagContainer();
        public TagContainer cancelAbilitiesWithTags = new TagContainer();
        public TagContainer blockAbilitiesWithTags = new TagContainer();
        [Tooltip("Tags the owner has while this is active.")] public TagContainer ownedTags = new TagContainer();
        public TagContainer requiredTags = new TagContainer();
        public TagContainer blockedTags = new TagContainer();
        public TagContainer sourceRequiredTags = new TagContainer();
        public TagContainer sourceBlockedTags = new TagContainer();
        public TagContainer targetRequiredTags = new TagContainer();
        public TagContainer targetBlockedTags = new TagContainer();
        public List<TriggerDef> triggers = new List<TriggerDef>();
        public List<ActivateEffectDef> onActivate = new List<ActivateEffectDef>();

        public override int Kind => AgesAbilityH.AGES_AB_ASSET_ABILITY;

        public override void Dependencies(ICollection<AbilityAsset> into)
        {
            if (cost != null) into.Add(cost);
            if (cooldown != null) into.Add(cooldown);
            foreach (var e in onActivate)
                if (e.effect != null) into.Add(e.effect);
        }

        protected override byte[] CookBlob() => AbilityCooker.Cook(this);
    }
}

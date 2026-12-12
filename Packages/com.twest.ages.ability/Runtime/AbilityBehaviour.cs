// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>One live activation, as seen by its script. A plain value; safe to keep across awaits.</summary>
    public readonly struct AbilityContext
    {
        public readonly AbilityWorld World;
        public readonly AgesAbActor ActorHandle;
        public readonly AgesAbActivation Activation;
        public readonly AgesAbGrant Grant;
        public readonly AbilityDefinition Definition;
        /// <summary>The trigger event: tag, magnitude and instigator (zero if not triggered).</summary>
        public readonly uint TriggerTag;
        public readonly float TriggerMagnitude;
        public readonly AgesAbActor Instigator;

        internal AbilityContext(AbilityWorld world, in AgesAbEvent e, AbilityDefinition definition)
        {
            World = world;
            ActorHandle = e.actor;
            Activation = new AgesAbActivation { id = e.handle };
            Grant = new AgesAbGrant { id = e.handle2 };
            Definition = definition;
            TriggerTag = e.tag;
            TriggerMagnitude = e.f0;
            Instigator = e.other;
        }

        /// <summary>The component of the actor, or null for a data-only actor.</summary>
        public AbilityActor Actor => World.Find(ActorHandle);
        public bool IsActive => World.IsActive(Activation);

        public bool Commit() => World.Commit(Activation);
        public void End() => World.End(Activation, false);
        public void Cancel() => World.End(Activation, true);

        public AgesAbApplyResult ApplyToSelf(EffectDefinition effect, float level = 1) => Apply(effect, ActorHandle, level);
        public AgesAbApplyResult ApplyToTarget(EffectDefinition effect, AbilityActor target, float level = 1) =>
            Apply(effect, target.Handle, level);

        public AgesAbApplyResult Apply(EffectDefinition effect, AgesAbActor target, float level = 1)
        {
            var spec = World.Spec(effect, target, ActorHandle, level);
            if (World.IsActive(Activation)) spec.activation = Activation;
            return World.Apply(spec);
        }

        AbilityWait Wait(WaitKind kind, uint key = 0, ulong handle = 0, float seconds = 0) =>
            World.IsActive(Activation)
                ? World.Waits.Add(kind, Activation.id, ActorHandle.id, key, handle, World.Time + seconds)
                : new AbilityWait(World.Waits, -1);

        public AbilityWait WaitDelay(float seconds) => Wait(WaitKind.Delay, seconds: seconds);
        public AbilityWait WaitGameplayEvent(string tag) => Wait(WaitKind.GameplayEvent, AgesTagId.Of(tag));
        public AbilityWait WaitTagAdded(string tag) => Wait(WaitKind.TagAdded, World.Watch(ActorHandle, AgesAbilityH.AGES_AB_WATCH_TAG, AgesTagId.Of(tag)));
        public AbilityWait WaitTagRemoved(string tag) => Wait(WaitKind.TagRemoved, World.Watch(ActorHandle, AgesAbilityH.AGES_AB_WATCH_TAG, AgesTagId.Of(tag)));
        public AbilityWait WaitAttributeChange(string attribute) => Wait(WaitKind.AttributeChange, World.Watch(ActorHandle, AgesAbilityH.AGES_AB_WATCH_ATTRIBUTE, AgesName.Id(attribute)));
        public AbilityWait WaitInputRelease() => Wait(WaitKind.InputRelease);
        public AbilityWait WaitConfirmCancel() => Wait(WaitKind.ConfirmCancel);
        public AbilityWait WaitEffectRemoved(AgesAbEffect effect) => Wait(WaitKind.EffectRemoved, handle: effect.id);
    }

    /// <summary>
    /// The script of an ability. Pick one on an AbilityDefinition; its serialized fields
    /// are the settings. Instances are copies of that template, pooled: one per grant, or
    /// one per activation for per-activation abilities.
    /// </summary>
    [Serializable]
    public abstract class AbilityBehaviour
    {
        public virtual AbilityTask OnActivate(AbilityContext context) => default;
        public virtual void OnInput(AbilityContext context, bool pressed) { }
        public virtual void OnEnd(AbilityContext context, bool cancelled) { }

        internal AbilityBehaviour Clone() => (AbilityBehaviour)MemberwiseClone();
    }
}

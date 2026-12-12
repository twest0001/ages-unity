// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>Applies an effect to the hero's target.</summary>
    [Serializable]
    public sealed class TargetEffectBehaviour : AbilityBehaviour
    {
        public EffectDefinition effect;

        public override AbilityTask OnActivate(AbilityContext context)
        {
            var hero = context.Actor != null ? context.Actor.GetComponent<ArenaHero>() : null;
            if (hero != null && hero.target != null && hero.target.IsRegistered) context.ApplyToTarget(effect, hero.target);
            return default;
        }
    }

    /// <summary>A projectile: it flies for distance / speed, then hits and ignites.</summary>
    [Serializable]
    public sealed class FireballBehaviour : AbilityBehaviour
    {
        public EffectDefinition hit;
        public EffectDefinition burning;
        [Min(0.1f)] public float speed = 14;

        public override async AbilityTask OnActivate(AbilityContext context)
        {
            var self = context.Actor;
            var hero = self != null ? self.GetComponent<ArenaHero>() : null;
            var target = hero != null ? hero.target : null;
            if (target == null)
            {
                context.End();
                return;
            }
            float seconds = Vector3.Distance(self.CueAnchor.position, target.CueAnchor.position) / speed;
            ArenaFight.Current?.Launch(self.CueAnchor.position, target.CueAnchor.position, seconds);
            var flight = await context.WaitDelay(seconds);
            if (!flight.Ok) return; // stunned out of it
            if (target != null && target.IsRegistered)
            {
                context.ApplyToTarget(hit, target);
                context.ApplyToTarget(burning, target);
            }
            context.End();
        }
    }

    /// <summary>A channelled shield: up while the input is held.</summary>
    [Serializable]
    public sealed class ShieldBehaviour : AbilityBehaviour
    {
        public EffectDefinition charge;
        public EffectDefinition held;
        public EffectDefinition drop;

        AgesAbEffect _held;

        public override async AbilityTask OnActivate(AbilityContext context)
        {
            context.ApplyToSelf(charge);
            _held = context.ApplyToSelf(held).effect;
            var release = await context.WaitInputRelease();
            if (release.Ok) context.End();
        }

        public override void OnEnd(AbilityContext context, bool cancelled)
        {
            if (_held.id != 0 && context.World.TryInfo(_held, out _)) context.World.Remove(_held);
            _held = default;
            context.ApplyToSelf(drop);
        }
    }
}

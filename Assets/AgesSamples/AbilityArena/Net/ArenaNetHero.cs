// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>
    /// A hero whose network identity comes from code: it keeps the Ability Actor from joining a
    /// scene world by itself. Also the scripted moves both net modes share.
    /// </summary>
    public sealed class ArenaNetHero : MonoBehaviour, IAbilityActorRegistrar
    {
        public const int ShieldInput = 5;
        const int TurnFrames = 30;

        /// <summary>
        /// The hero's components on an object that is still inactive. Abilities are listed
        /// fireball, heal, haste, stun, shield, regen; all but the last take input ids 1..5.
        /// </summary>
        public static AbilityActor AddTo(GameObject go, AttributeSchema schema, IReadOnlyList<AbilityDefinition> abilities, int team)
        {
            go.AddComponent<ArenaNetHero>();
            var actor = go.GetComponent<AbilityActor>();
            if (actor == null) actor = go.AddComponent<AbilityActor>();
            actor.schema = schema;
            actor.abilities = new List<AbilityActor.StartAbility>();
            for (int i = 0; i < abilities.Count; i++)
                actor.abilities.Add(new AbilityActor.StartAbility { ability = abilities[i], inputId = i < 5 ? i + 1 : -1 });
            var hero = go.AddComponent<ArenaHero>();
            hero.team = team;
            return actor;
        }

        /// <summary>
        /// One scripted decision for a hero. Everything follows from the frame and the slot.
        /// Returns true when it asked to activate an ability.
        /// </summary>
        public static bool Act(int frame, int slot, ArenaHero hero, IReadOnlyList<AbilityDefinition> abilities)
        {
            if (frame % TurnFrames != slot * 7) return false;
            var actor = hero.Actor;
            if (!actor.IsRegistered) return false;
            switch ((frame / TurnFrames + slot * 3) % 8)
            {
                case 3: return actor.TryActivate(abilities[1]).result >= 0;
                case 4: return actor.TryActivate(abilities[2]).result >= 0;
                case 5: return actor.TryActivate(abilities[3]).result >= 0;
                case 6: actor.World.Input(actor.Handle, ShieldInput, true); return false;
                case 7: actor.World.Input(actor.Handle, ShieldInput, false); return false;
                default: return actor.TryActivate(abilities[0]).result >= 0;
            }
        }

        /// <summary>Server: brings a hero back when it runs out of health.</summary>
        public static void Revive(AbilityActor actor)
        {
            if (!actor.IsRegistered || actor.Get("Health") > 0) return;
            actor.World.SetBase(actor.Handle, "Health", actor.Get("MaxHealth"));
        }

        /// <summary>The first attribute on which two peers disagree about an actor, or null.</summary>
        public static string Difference(AbilityActor server, AbilityActor client)
        {
            foreach (var name in s_Compared)
            {
                float a = server.Get(name), b = client.Get(name);
                if (!(Mathf.Abs(a - b) <= 1e-4f)) return $"{name}: server {a}, client {b}";
            }
            return null;
        }

        static readonly string[] s_Compared = { "Health", "Mana", "MaxHealth", "MaxMana", "MoveSpeed", "Shield" };

        /// <summary>
        /// A copy of the sample's hero schema with every lasting attribute replicated, which a
        /// networked actor needs. It has its own id, so the original is untouched.
        /// </summary>
        public static AttributeSchema Replicated(AttributeSchema schema)
        {
            var copy = Instantiate(schema);
            copy.name = schema.name + " (replicated)";
            copy.Id = schema.Id ^ 0x4E4554UL;
            for (int i = 0; i < copy.attributes.Count; i++)
            {
                var a = copy.attributes[i];
                a.replicated = !a.meta;
                copy.attributes[i] = a;
            }
            return copy;
        }
    }
}

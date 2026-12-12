// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// Receives animation events. In a clip add an event with function AbilityEvent and a
    /// string "event:Tag" (a gameplay event to this actor) or "cue:Tag" (run a cue); the
    /// float parameter is the magnitude.
    /// </summary>
    [AddComponentMenu("AGES/Abilities/Ability Animation Events")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AnimationEvents.png")]
    public sealed class AbilityAnimationEvents : MonoBehaviour
    {
        public const string FunctionName = nameof(AbilityEvent);
        public const string EventPrefix = "event:";
        public const string CuePrefix = "cue:";

        [Tooltip("The actor; found on this object or a parent if empty.")] public AbilityActor actor;

        void Awake()
        {
            if (actor == null) actor = GetComponentInParent<AbilityActor>();
        }

        public void AbilityEvent(AnimationEvent e) => Send(e.stringParameter, e.floatParameter);

        public void Send(string command, float magnitude = 0)
        {
            if (actor == null || !actor.IsRegistered || string.IsNullOrEmpty(command)) return;
            if (command.StartsWith(EventPrefix, StringComparison.Ordinal))
                actor.SendEvent(command.Substring(EventPrefix.Length), magnitude, actor);
            else if (command.StartsWith(CuePrefix, StringComparison.Ordinal))
                actor.World.SendCue(actor.Handle, command.Substring(CuePrefix.Length), magnitude: magnitude);
            else
                Debug.LogWarning($"{name}: animation event '{command}' needs an event: or cue: prefix", this);
        }
    }
}

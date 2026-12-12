// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Sets parameters on the target actor's Animator.</summary>
    [AddComponentMenu("AGES/Abilities/Cues/Animator Trigger Cue")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/Cue.png")]
    public sealed class AnimatorTriggerCue : CueHandler
    {
        [Tooltip("Trigger set when the cue executes or becomes active.")] public string trigger;
        [Tooltip("Bool true while a lasting cue is active.")] public string activeBool;

        Animator _animator;

        void Fire(in CueParameters cue, bool? active)
        {
            if (active != false) _animator = cue.Target != null ? cue.Target.GetComponentInChildren<Animator>() : null;
            if (_animator == null) return;
            if (active != false && !string.IsNullOrEmpty(trigger)) _animator.SetTrigger(trigger);
            if (active.HasValue && !string.IsNullOrEmpty(activeBool)) _animator.SetBool(activeBool, active.Value);
        }

        public override void OnExecuted(in CueParameters cue) => Fire(cue, null);
        public override void OnActive(in CueParameters cue) => Fire(cue, true);
        public override void OnRemoved(in CueParameters cue) => Fire(cue, false);
    }
}

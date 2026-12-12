// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>What a cue is told.</summary>
    public struct CueParameters
    {
        public AbilityWorld World;
        public AgesAbActor Actor;
        /// <summary>Null for data-only actors.</summary>
        public AbilityActor Target;
        public AbilityActor Instigator;
        public uint Tag;
        public Vector3 Position;
        public Vector3 Normal;
        public float RawMagnitude;
        public float NormalizedMagnitude;
        public float Level;
        public float AbilityLevel;
        public bool Predicted;
    }

    /// <summary>
    /// The presentation of a cue tag: a component on a prefab. Instances are pooled.
    /// A cue that lasts gets OnActive, WhileActive and OnRemoved; a one-off gets
    /// OnExecuted and goes back to the pool after its lifetime.
    /// </summary>
    public abstract class CueHandler : MonoBehaviour
    {
        [Tooltip("Seconds a one-off instance stays before it is pooled again.")]
        [Min(0)] public float lifetime = 1.5f;
        [Tooltip("Lasting cues keep this offset from the target.")] public Vector3 offset;

        public virtual void OnExecuted(in CueParameters cue) { }
        public virtual void OnActive(in CueParameters cue) { }
        public virtual void WhileActive(in CueParameters cue) { }
        public virtual void OnRemoved(in CueParameters cue) { }
        /// <summary>Called once a frame while the instance is out of the pool.</summary>
        public virtual void Tick(float dt) { }
        /// <summary>Called when the instance goes back to the pool.</summary>
        public virtual void Recycle() { }
    }
}

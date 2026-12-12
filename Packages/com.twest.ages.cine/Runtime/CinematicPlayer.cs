// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Cine
{
    /// <summary>
    /// Drives properties the package does not apply itself (float, vector, color, bool, integer
    /// and name tracks). Put it on the bound object. `id` is the name id of the property.
    /// </summary>
    public interface ICinematicPropertyTarget
    {
        /// <summary>Write the current value; false when this object has no such property.</summary>
        bool TryGet(uint id, double[] values, int count);
        void Set(uint id, double[] values, int count);
    }

    public enum CineLoopMode { None, Repeat, PingPong }

    [AddComponentMenu("AGES/Cinematics/Cinematic Player")]
    public sealed class CinematicPlayer : MonoBehaviour
    {
        [Serializable]
        public struct Binding
        {
            public string name;
            [Tooltip("The scene object, or the prefab to instantiate for a spawnable binding.")]
            public GameObject target;
        }

        [Serializable]
        public sealed class CineEvent : UnityEvent<string, int, float> { }

        public CinematicSequence sequence;
        public List<Binding> bindings = new List<Binding>();
        public bool playOnEnable = true;
        public float rate = 1f;
        public CineLoopMode loopMode;
        [Tooltip("Extra passes; -1 loops forever.")]
        public int loopCount = -1;
        [Tooltip("Keep the last frame instead of restoring when playback finishes.")]
        public bool holdOnFinish;

        public CineEvent eventFired = new CineEvent();
        public UnityEvent finished = new UnityEvent();

        internal CinematicWorld.Instance Instance;

        void OnEnable()
        {
            if (!sequence || !Application.isPlaying) return;
            Instance = CinematicWorld.Current.Add(this);
            if (playOnEnable) Play();
        }

        void OnDisable()
        {
            var world = CinematicWorld.Existing;
            if (Instance != null && world) world.Remove(Instance);
            Instance = null;
        }

        public void Play()
        {
            if (Instance != null) CinematicWorld.Current.Play(Instance, rate, (int)loopMode, loopCount);
        }

        public void Pause()
        {
            if (Instance != null) CinematicWorld.Current.Pause(Instance);
        }

        public void Stop()
        {
            if (Instance != null) CinematicWorld.Current.Stop(Instance);
        }

        /// <summary>Move the playhead. A scrub may fire events; a jump never does.</summary>
        public void SetTime(double seconds, bool scrub = false)
        {
            if (Instance != null) CinematicWorld.Current.SetTime(Instance, seconds, scrub);
        }

        public GameObject Resolve(uint nameId)
        {
            foreach (var b in bindings)
                if (CineCooker.NameId(b.name) == nameId) return b.target;
            return null;
        }
    }
}

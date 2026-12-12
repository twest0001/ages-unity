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
    [UnityEngine.Icon("Packages/com.twest.ages.cine/Editor/Icons/AgesCineComponent.png")]
    public sealed class CinematicPlayer : MonoBehaviour
    {
        [Serializable]
        public struct Binding
        {
            [Tooltip("Name of the sequence binding this entry fills.")]
            public string name;
            [Tooltip("The scene object, or the prefab to instantiate for a spawnable binding.")]
            public GameObject target;
        }

        [Serializable]
        public sealed class CineEvent : UnityEvent<string, int, float> { }

        [Tooltip("Cinematic sequence this player plays.")]
        public CinematicSequence sequence;
        [Tooltip("Scene objects or prefabs that fill the sequence's named bindings.")]
        public List<Binding> bindings = new List<Binding>();
        [Tooltip("Start playing as soon as the component is enabled.")]
        public bool playOnEnable = true;
        [Tooltip("Playback speed multiplier; 1 is normal, 0.5 is half speed, negative plays backward.")]
        public float rate = 1f;
        [Tooltip("What happens at the end: stop, repeat from the start, or play back and forth.")]
        public CineLoopMode loopMode;
        [Tooltip("Extra passes; -1 loops forever.")]
        public int loopCount = -1;
        [Tooltip("Color a fade track covers the screen with; black by default.")]
        public Color fadeColor = Color.black;
        [Tooltip("Keep the last frame instead of restoring when playback finishes.")]
        public bool holdOnFinish;

        [Tooltip("Raised when the sequence fires an event key; passes its name, integer, and float values.")]
        public CineEvent eventFired = new CineEvent();
        [Tooltip("Raised when playback finishes.")]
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

        /// <summary>The playhead in seconds, or 0 when the player is not running.</summary>
        public double TimeSeconds
            => Instance != null && CinematicWorld.Existing && CinematicWorld.Existing.TryInfo(Instance, out var t, out _, out _) ? t : 0;

        public bool IsPlaying
            => Instance != null && CinematicWorld.Existing && CinematicWorld.Existing.TryInfo(Instance, out _, out var p, out _) && p;

        public bool IsPaused
            => Instance != null && CinematicWorld.Existing && CinematicWorld.Existing.TryInfo(Instance, out _, out _, out var p) && p;

        /// <summary>How far a fade track covers the screen right now, 0 (clear) to 1 (covered).</summary>
        public float CurrentFade => Instance != null ? Instance.Fade : 0f;

        public GameObject Resolve(uint nameId)
        {
            foreach (var b in bindings)
                if (CineCooker.NameId(b.name) == nameId) return b.target;
            return null;
        }
    }
}

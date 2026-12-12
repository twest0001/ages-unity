// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cine
{
    /// <summary>Track kinds, with the values of AGES_CINE_TRACK_*.</summary>
    public enum CineTrackType
    {
        Transform = 0, Float = 1, Double = 2, Vector = 3, Color = 4, Bool = 5, Integer = 6, Byte = 7, Name = 8,
        Visibility = 9, Activation = 10, Animation = 11, Audio = 12, AudioTrigger = 13, CameraCut = 14, Event = 15,
        Fade = 16, TimeDilation = 17, Sequence = 18
    }

    public enum CineBlend { Absolute, Relative, Additive, AdditiveFromBase, Override }
    public enum CineCompletion { Keep, Restore }
    public enum CineExtrapolation { Constant, Linear, Cycle, CycleWithOffset, Oscillate, None }
    public enum CineInterpolation { Constant, Linear, Cubic }
    public enum CineTangent { User, Break, Auto, SmartAuto }

    [Serializable]
    public struct CineKey
    {
        [Tooltip("Time of the key in ticks.")]
        public int tick;
        [Tooltip("Value of the channel at the key.")]
        public double value;
        [Tooltip("How the value moves to the next key: constant, linear, or cubic.")]
        public CineInterpolation interpolation;
        [Tooltip("How the tangent handles of a cubic key are set: by hand, broken, or automatic.")]
        public CineTangent tangent;
        [Tooltip("Slope of the curve arriving at the key and leaving it, when tangents are set by hand.")]
        public float arriveTangent, leaveTangent;
        [Tooltip("Handle lengths; used only when weighted.")]
        public float arriveWeight, leaveWeight;
        [Tooltip("Use the handle length to shape the curve arriving at and leaving the key.")]
        public bool weightedArrive, weightedLeave;

        public uint Flags => (uint)interpolation | ((uint)tangent << 4)
            | (weightedArrive ? 0x100u : 0u) | (weightedLeave ? 0x200u : 0u);
    }

    [Serializable]
    public struct CineEventKey
    {
        [Tooltip("Time of the event in ticks.")]
        public int tick;
        [Tooltip("Name passed to the event listeners when the event fires.")]
        public string eventName;
        [Tooltip("Integer value passed to the event listeners.")]
        public int intValue;
        [Tooltip("Float value passed to the event listeners.")]
        public float floatValue;
    }

    [Serializable]
    public sealed class CineChannel
    {
        [Tooltip("How the channel continues before its first key.")]
        public CineExtrapolation preExtrapolation;
        [Tooltip("How the channel continues after its last key.")]
        public CineExtrapolation postExtrapolation;
        [Tooltip("Use the default value below when the channel has no keys.")]
        public bool hasDefault;
        [Tooltip("Value used when the channel has no keys.")]
        public double defaultValue;
        [Tooltip("Keys that define the channel's curve over time.")]
        public List<CineKey> keys = new List<CineKey>();
    }

    [Serializable]
    public sealed class CineSection
    {
        [Tooltip("Start time of the section in ticks.")]
        public int startTick;
        [Tooltip("End time of the section in ticks.")]
        public int endTick = 24000;
        [Tooltip("Stacking order of overlapping sections; higher draws on top.")]
        public int order;
        [Tooltip("Row of the section within its track in the editor.")]
        public int row;
        [Tooltip("Turn the section off to skip it without deleting it.")]
        public bool active = true;
        [Tooltip("How the section's values combine with the value underneath: absolute, relative, additive, or override.")]
        public CineBlend blend;
        [Tooltip("What happens to the animated value when the section ends: keep it or restore the original.")]
        public CineCompletion completion = CineCompletion.Restore;
        [Min(0)] public int easeInTicks;
        [Min(0)] public int easeOutTicks;
        [Tooltip("cubic in-out")]
        public int easeInCurve = 9;   // cubic in-out
        [Tooltip("Easing curve used for the fade-out at the end of the section; the default is cubic in-out.")]
        public int easeOutCurve = 9;
        [Tooltip("Fire the event keys again each time the section repeats.")]
        public bool repeatEvent;
        [Tooltip("Animated value channels of the section.")]
        public List<CineChannel> channels = new List<CineChannel>();
        [Tooltip("Event keys placed in the section.")]
        public List<CineEventKey> events = new List<CineEventKey>();

        [Header("Animation and audio")]
        [Tooltip("Animation clip played by the section.")]
        public AnimationClip animationClip;
        [Tooltip("Audio clip played by the section.")]
        public AudioClip audioClip;
        [Tooltip("Ticks trimmed from the start and end of the clip, and the offset where its loop restarts.")]
        public int clipStartOffsetTicks, clipEndOffsetTicks, clipFirstLoopOffsetTicks;
        [Min(0.0001f)] public float playRate = 1f;
        [Tooltip("Play the clip backward, and repeat it until the section ends.")]
        public bool reverse, loop = true;
        [Tooltip("Animation slot the clip plays in.")]
        public string slotName = "Default";

        [Header("Camera cut")]
        [Tooltip("Camera binding that the view switches to while the section is active, as an index into the bindings.")]
        public int cameraBinding;

        [Header("Nested sequence")]
        [Tooltip("Another sequence that plays inside this section.")]
        public CinematicSequence sequence;
        [Tooltip("Repeat the nested sequence until the section ends.")]
        public bool loopSequence;
        [Tooltip("Priority bias used to order the nested sequence against other sections; higher wins.")]
        public int bias;
    }

    [Serializable]
    public sealed class CineTrack
    {
        [Tooltip("What the track animates, such as transform, a float, audio, or a camera cut.")]
        public CineTrackType type;
        [Tooltip("Index into the bindings, or -1 for a master track.")]
        public int binding = -1;
        [Tooltip("Name of the property on the bound object that the track animates.")]
        public string propertyName;
        [Tooltip("Mute turns the track off, exclusive rows lets only one row play, and additive layer blends it on top.")]
        public bool muted, exclusiveRows, additiveLayer;
        [Tooltip("Order of the track's layer; higher layers are applied later.")]
        public int layerOrder;
        [Tooltip("Identifier of the animation mask the track's layer uses.")]
        public int layerMaskId;
        [Tooltip("Sections that make up the track over time.")]
        public List<CineSection> sections = new List<CineSection>();
    }

    [Serializable]
    public struct CineBinding
    {
        [Tooltip("Name that the player uses to find the object this binding refers to.")]
        public string name;
        [Tooltip("Create the object at play time from a prefab instead of using one already in the scene.")]
        public bool spawnable;
        [Tooltip("Index of the parent binding, or -1.")]
        public int parent;
    }

    [CreateAssetMenu(fileName = "CinematicSequence", menuName = "AGES/Cinematics/Cinematic Sequence")]
    [UnityEngine.Icon("Packages/com.twest.ages.cine/Editor/Icons/AgesCineAsset.png")]
    public sealed class CinematicSequence : ScriptableObject
    {
        [Tooltip("Ticks per second of the sequence as a fraction, x over y; the default is 24000 ticks per second.")]
        public Vector2Int tickRate = new Vector2Int(24000, 1);
        [Tooltip("Frames per second shown in the editor as a fraction, x over y.")]
        public Vector2Int displayRate = new Vector2Int(30, 1);
        [Tooltip("First tick of the playable range.")]
        public int startTick;
        [Tooltip("Last tick of the playable range.")]
        public int endTick = 120000;
        [Tooltip("Named slots in the sequence that scene objects can fill.")]
        public List<CineBinding> bindings = new List<CineBinding>();
        [Tooltip("Tracks that animate the bindings over time.")]
        public List<CineTrack> tracks = new List<CineTrack>();

        /// <summary>Bumped on every edit. Nothing recooks a playing sequence yet.</summary>
        public int Revision { get; private set; }
        public double TicksPerSecond => tickRate.y != 0 ? (double)tickRate.x / tickRate.y : 0;
        void OnValidate() => Revision++;
        public void MarkEdited() => Revision++;
    }
}

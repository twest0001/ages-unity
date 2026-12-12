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
        public int tick;
        public double value;
        public CineInterpolation interpolation;
        public CineTangent tangent;
        public float arriveTangent, leaveTangent;
        [Tooltip("Handle lengths; used only when weighted.")]
        public float arriveWeight, leaveWeight;
        public bool weightedArrive, weightedLeave;

        public uint Flags => (uint)interpolation | ((uint)tangent << 4)
            | (weightedArrive ? 0x100u : 0u) | (weightedLeave ? 0x200u : 0u);
    }

    [Serializable]
    public struct CineEventKey
    {
        public int tick;
        public string eventName;
        public int intValue;
        public float floatValue;
    }

    [Serializable]
    public sealed class CineChannel
    {
        public CineExtrapolation preExtrapolation;
        public CineExtrapolation postExtrapolation;
        public bool hasDefault;
        public double defaultValue;
        public List<CineKey> keys = new List<CineKey>();
    }

    [Serializable]
    public sealed class CineSection
    {
        public int startTick;
        public int endTick = 24000;
        public int order;
        public int row;
        public bool active = true;
        public CineBlend blend;
        public CineCompletion completion = CineCompletion.Restore;
        [Min(0)] public int easeInTicks;
        [Min(0)] public int easeOutTicks;
        public int easeInCurve = 9;   // cubic in-out
        public int easeOutCurve = 9;
        public bool repeatEvent;
        public List<CineChannel> channels = new List<CineChannel>();
        public List<CineEventKey> events = new List<CineEventKey>();

        [Header("Animation and audio")]
        public AnimationClip animationClip;
        public AudioClip audioClip;
        public int clipStartOffsetTicks, clipEndOffsetTicks, clipFirstLoopOffsetTicks;
        [Min(0.0001f)] public float playRate = 1f;
        public bool reverse, loop = true;
        public string slotName = "Default";

        [Header("Camera cut")]
        public int cameraBinding;

        [Header("Nested sequence")]
        public CinematicSequence sequence;
        public bool loopSequence;
        public int bias;
    }

    [Serializable]
    public sealed class CineTrack
    {
        public CineTrackType type;
        [Tooltip("Index into the bindings, or -1 for a master track.")]
        public int binding = -1;
        public string propertyName;
        public bool muted, exclusiveRows, additiveLayer;
        public int layerOrder;
        public int layerMaskId;
        public List<CineSection> sections = new List<CineSection>();
    }

    [Serializable]
    public struct CineBinding
    {
        public string name;
        public bool spawnable;
        [Tooltip("Index of the parent binding, or -1.")]
        public int parent;
    }

    [CreateAssetMenu(fileName = "CinematicSequence", menuName = "AGES/Cinematics/Cinematic Sequence")]
    public sealed class CinematicSequence : ScriptableObject
    {
        public Vector2Int tickRate = new Vector2Int(24000, 1);
        public Vector2Int displayRate = new Vector2Int(30, 1);
        public int startTick;
        public int endTick = 120000;
        public List<CineBinding> bindings = new List<CineBinding>();
        public List<CineTrack> tracks = new List<CineTrack>();

        /// <summary>Bumped on every edit. Nothing recooks a playing sequence yet.</summary>
        public int Revision { get; private set; }
        public double TicksPerSecond => tickRate.y != 0 ? (double)tickRate.x / tickRate.y : 0;
        void OnValidate() => Revision++;
        public void MarkEdited() => Revision++;
    }
}

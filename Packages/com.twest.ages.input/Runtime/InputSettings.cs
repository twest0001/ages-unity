// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The modifiers and triggers an action or mapping can carry, as authored, and
// how each is written into an asset blob (ages_input.h).
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.InputMapping
{
    public enum InputValueType { Bool = 0, Axis1D = 1, Axis2D = 2, Axis3D = 3 }
    public enum InputAccumulation { HighestAbsolute = 0, Sum = 1 }
    public enum DeadZoneType { Axial = 0, Radial = 1, UnscaledRadial = 2 }
    public enum SwizzleOrder { YXZ = 0, ZYX = 1, XZY = 2, YZX = 3, ZXY = 4 }
    public enum FovScalingType { Standard = 0, Angle = 1 }

    public enum SmoothDeltaMethod
    {
        Lerp = 1, InterpTo, InterpConstantTo, CircularIn, CircularOut, CircularInOut, EaseIn, EaseOut, EaseInOut,
        ExpoIn, ExpoOut, ExpoInOut, SinIn, SinOut, SinInOut,
    }

    /// <summary>ages_input_modifier_def being filled in.</summary>
    public struct ModifierRecord
    {
        public int Type;
        public uint Flags;
        public int Mode;
        public uint CurveFirst, CurveCountX, CurveCountY, CurveCountZ;
        public Vector3 P;
    }

    /// <summary>ages_input_trigger_def being filled in.</summary>
    public struct TriggerRecord
    {
        public int Type;
        public uint Flags;
        public float Actuation, P0, P1;
        public int I0;
        public uint ActionId;
    }

    [Serializable]
    public abstract class InputModifierSettings
    {
        internal ModifierRecord Cook(List<float> curves)
        {
            var r = new ModifierRecord();
            Write(ref r, curves);
            return r;
        }

        protected abstract void Write(ref ModifierRecord r, List<float> curves);
    }

    [Serializable]
    public sealed class DeadZoneModifier : InputModifierSettings
    {
        [Tooltip("Dead zone shape: axial treats each axis alone; the radial kinds treat the axes together.")]
        public DeadZoneType type = DeadZoneType.Radial;
        [Tooltip("Input below this magnitude counts as zero.")]
        [Min(0)] public float lowerThreshold = 0.2f;
        [Tooltip("Input above this magnitude counts as full.")]
        public float upperThreshold = 1f;

        protected override void Write(ref ModifierRecord r, List<float> curves)
        {
            r.Type = 1;
            r.Mode = (int)type;
            r.P = new Vector3(lowerThreshold, upperThreshold, 0);
        }
    }

    [Serializable]
    public sealed class ScalarModifier : InputModifierSettings
    {
        [Tooltip("Multiplier applied to each axis of the input.")]
        public Vector3 scalar = Vector3.one;
        protected override void Write(ref ModifierRecord r, List<float> curves) { r.Type = 2; r.P = scalar; }
    }

    [Serializable]
    public sealed class ScaleByDeltaTimeModifier : InputModifierSettings
    {
        protected override void Write(ref ModifierRecord r, List<float> curves) => r.Type = 3;
    }

    [Serializable]
    public sealed class NegateModifier : InputModifierSettings
    {
        [Tooltip("Which axes have their sign flipped.")]
        public bool x = true, y = true, z = true;
        protected override void Write(ref ModifierRecord r, List<float> curves)
        {
            r.Type = 4;
            r.Flags = (x ? 1u : 0) | (y ? 2u : 0) | (z ? 4u : 0);
        }
    }

    [Serializable]
    public sealed class SmoothModifier : InputModifierSettings
    {
        protected override void Write(ref ModifierRecord r, List<float> curves) => r.Type = 5;
    }

    [Serializable]
    public sealed class SmoothDeltaModifier : InputModifierSettings
    {
        [Tooltip("Smoothing method applied to the input change each frame.")]
        public SmoothDeltaMethod method = SmoothDeltaMethod.Lerp;
        [Tooltip("How quickly the smoothed value follows the input; higher follows faster.")]
        public float speed = 0.5f;
        [Tooltip("Exponent of the easing when the method uses it; 1 is linear.")]
        public float easingExponent = 2f;
        protected override void Write(ref ModifierRecord r, List<float> curves)
        {
            r.Type = 6;
            r.Mode = (int)method;
            r.P = new Vector3(speed, easingExponent, 0);
        }
    }

    [Serializable]
    public sealed class ResponseCurveExponentialModifier : InputModifierSettings
    {
        [Tooltip("Exponent applied to each axis; above 1 softens small inputs, below 1 boosts them.")]
        public Vector3 exponent = Vector3.one;
        protected override void Write(ref ModifierRecord r, List<float> curves) { r.Type = 7; r.P = exponent; }
    }

    [Serializable]
    public sealed class ResponseCurveUserModifier : InputModifierSettings
    {
        /// <summary>Points sampled from each curve when cooking.</summary>
        public const int Samples = 65;

        [Tooltip("Response curve for the X axis; input from -1 to 1 maps to the curve's value.")]
        public AnimationCurve x = AnimationCurve.Linear(-1, -1, 1, 1);
        [Tooltip("Response curve for the Y axis; input from -1 to 1 maps to the curve's value.")]
        public AnimationCurve y = AnimationCurve.Linear(-1, -1, 1, 1);
        [Tooltip("Response curve for the Z axis; input from -1 to 1 maps to the curve's value.")]
        public AnimationCurve z = AnimationCurve.Linear(-1, -1, 1, 1);

        protected override void Write(ref ModifierRecord r, List<float> curves)
        {
            r.Type = 8;
            r.CurveFirst = (uint)curves.Count;
            r.CurveCountX = Bake(x, curves);
            r.CurveCountY = Bake(y, curves);
            r.CurveCountZ = Bake(z, curves);
        }

        static uint Bake(AnimationCurve c, List<float> into)
        {
            if (c == null || c.length == 0) return 0; // the axis reads as 0
            float first = c[0].time, last = c[c.length - 1].time;
            int n = last > first ? Samples : 1;
            for (int i = 0; i < n; i++)
            {
                float t = n == 1 ? first : Mathf.Lerp(first, last, i / (float)(n - 1));
                into.Add(t);
                into.Add(c.Evaluate(t));
            }
            return (uint)n;
        }
    }

    [Serializable]
    public sealed class FovScalingModifier : InputModifierSettings
    {
        [Tooltip("How the field of view of the player's camera scales the input.")]
        public FovScalingType type = FovScalingType.Standard;
        [Tooltip("Strength of the field of view scaling; 1 is unchanged.")]
        public float scale = 1f;
        protected override void Write(ref ModifierRecord r, List<float> curves)
        {
            r.Type = 9;
            r.Mode = (int)type;
            r.P = new Vector3(scale, 0, 0);
        }
    }

    /// <summary>Device axes (x right, y forward, z up) to Unity world axes.</summary>
    [Serializable]
    public sealed class ToWorldSpaceModifier : InputModifierSettings
    {
        protected override void Write(ref ModifierRecord r, List<float> curves) => r.Type = 10;
    }

    [Serializable]
    public sealed class SwizzleModifier : InputModifierSettings
    {
        [Tooltip("Order the axes are rearranged into, for example YXZ swaps X and Y.")]
        public SwizzleOrder order = SwizzleOrder.YXZ;
        protected override void Write(ref ModifierRecord r, List<float> curves) { r.Type = 11; r.Mode = (int)order; }
    }

    [Serializable]
    public abstract class InputTriggerSettings
    {
        /// <summary>Magnitude at which the input counts.</summary>
        [Tooltip("Input magnitude at which the trigger counts the input as actuated; 0 to 1 for most devices.")]
        [Min(0)] public float actuationThreshold = 0.5f;

        internal TriggerRecord Cook()
        {
            var r = new TriggerRecord { Actuation = actuationThreshold };
            Write(ref r);
            return r;
        }

        protected abstract void Write(ref TriggerRecord r);
    }

    [Serializable]
    public sealed class DownTrigger : InputTriggerSettings
    {
        protected override void Write(ref TriggerRecord r) => r.Type = 1;
    }

    [Serializable]
    public sealed class PressedTrigger : InputTriggerSettings
    {
        protected override void Write(ref TriggerRecord r) => r.Type = 2;
    }

    [Serializable]
    public sealed class ReleasedTrigger : InputTriggerSettings
    {
        protected override void Write(ref TriggerRecord r) => r.Type = 3;
    }

    /// <summary>A trigger that times how long the input is held.</summary>
    [Serializable]
    public abstract class TimedTrigger : InputTriggerSettings
    {
        [Tooltip("Count time with the game's time scale, so slow motion and pause stretch the timing.")]
        public bool affectedByTimeScale;
        protected uint TimeFlags => affectedByTimeScale ? 4u : 0u;
    }

    [Serializable]
    public sealed class HoldTrigger : TimedTrigger
    {
        [Tooltip("Seconds the input must be held before the trigger fires.")]
        [Min(0)] public float holdSeconds = 1f;
        [Tooltip("Fire only once per hold instead of every frame after the hold time.")]
        public bool oneShot;
        protected override void Write(ref TriggerRecord r)
        {
            r.Type = 4;
            r.P0 = holdSeconds;
            r.Flags = TimeFlags | (oneShot ? 1u : 0);
        }
    }

    [Serializable]
    public sealed class HoldAndReleaseTrigger : TimedTrigger
    {
        [Min(0)] public float holdSeconds = 0.5f;
        protected override void Write(ref TriggerRecord r) { r.Type = 5; r.P0 = holdSeconds; r.Flags = TimeFlags; }
    }

    [Serializable]
    public sealed class TapTrigger : TimedTrigger
    {
        [Min(0)] public float releaseWithinSeconds = 0.2f;
        protected override void Write(ref TriggerRecord r) { r.Type = 6; r.P0 = releaseWithinSeconds; r.Flags = TimeFlags; }
    }

    [Serializable]
    public sealed class RepeatedTapTrigger : TimedTrigger
    {
        [Min(0)] public float releaseWithinSeconds = 0.2f;
        [Min(0)] public float repeatDelaySeconds = 0.5f;
        [Min(1)] public int taps = 2;
        protected override void Write(ref TriggerRecord r)
        {
            r.Type = 7;
            r.P0 = releaseWithinSeconds;
            r.P1 = repeatDelaySeconds;
            r.I0 = taps;
            r.Flags = TimeFlags;
        }
    }

    [Serializable]
    public sealed class PulseTrigger : TimedTrigger
    {
        [Tooltip("Seconds between pulses while the input is held.")]
        [Min(0)] public float intervalSeconds = 1f;
        [Min(0), Tooltip("0 = no limit")] public int limit;
        [Tooltip("Fire a pulse immediately when the input first actuates.")]
        public bool triggerOnStart = true;
        protected override void Write(ref TriggerRecord r)
        {
            r.Type = 8;
            r.P0 = intervalSeconds;
            r.I0 = limit;
            r.Flags = TimeFlags | (triggerOnStart ? 2u : 0);
        }
    }

    [Serializable]
    public sealed class ChordTrigger : InputTriggerSettings
    {
        [Tooltip("Other action that must be active for this trigger to fire, so the two act as a chord.")]
        public AgesInputAction chordAction;
        protected override void Write(ref TriggerRecord r)
        {
            r.Type = 9;
            r.ActionId = chordAction != null ? chordAction.Id : 0;
        }
    }
}

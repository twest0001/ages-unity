// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Parametric locomotion: feet follow planted/swing paths solved with two-bone IK,
// the root travels, the arms counter-swing. No recorded motion.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>One clip's motion: speed and heading change over its length.</summary>
    public struct GaitSpec
    {
        public string name;
        public float duration;       // seconds
        public float startSpeed;     // m/s
        public float endSpeed;
        public float turnDegrees;    // total, over the clip
        public bool loop;
        public bool inPlace;         // no travel: for plain Mecanim characters that stand still
        public bool pivot;           // slow to a stop, turn, speed up: plants and reverses instead of arcing

        /// <summary>Speed (m/s) and turn so far (degrees) at a point u in [0, 1] of the clip.</summary>
        public void At(float u, out float speed, out float yaw)
        {
            if (!pivot)
            {
                speed = Mathf.Lerp(startSpeed, endSpeed, Smooth(u));
                yaw = turnDegrees * Smooth(u);
                return;
            }
            // Down to zero over the first half, up over the second; most of the turn happens while slow.
            speed = u < 0.5f ? startSpeed * (1f - Smooth(2f * u)) : endSpeed * Smooth(2f * u - 1f);
            yaw = turnDegrees * Smooth(Mathf.Clamp01((u - 0.2f) / 0.6f));
        }

        static float Smooth(float u) => u * u * (3f - 2f * u);

        public static GaitSpec Loop(string name, float speed) =>
            new GaitSpec { name = name, startSpeed = speed, endSpeed = speed, loop = true, duration = speed <= 0 ? 2f : Cycle(speed) };

        /// <summary>Seconds per two steps at a speed.</summary>
        public static float Cycle(float speed) => speed <= 2f ? Mathf.Lerp(1.25f, 0.95f, speed / 2f) : Mathf.Lerp(0.8f, 0.62f, (speed - 2f) / 3f);
    }

    public static class GaitGenerator
    {
        public const float WalkSlow = 1.0f, Walk = 1.5f, Jog = 3.0f, Run = 4.5f;
        const int Rate = 30;

        /// <summary>Idle, four speeds, start, stop, speed changes between neighbouring speeds, 45/90/180 degree
        /// turns each way at walk and jog, and 180 degree pivots (walk, walk to jog, jog).</summary>
        public static List<GaitSpec> Library()
        {
            var list = new List<GaitSpec>
            {
                GaitSpec.Loop("Idle", 0f),
                GaitSpec.Loop("WalkSlow", WalkSlow),
                GaitSpec.Loop("Walk", Walk),
                GaitSpec.Loop("Jog", Jog),
                GaitSpec.Loop("Run", Run),
                new GaitSpec { name = "Start", duration = 1.2f, startSpeed = 0, endSpeed = Walk },
                new GaitSpec { name = "Stop", duration = 1.2f, startSpeed = Walk, endSpeed = 0 },
            };
            foreach (var (gait, speed) in new[] { ("Turn", Walk), ("JogTurn", Jog) })
                foreach (int angle in new[] { 45, 90, 180 })
                    foreach (var (side, sign) in new[] { ("Left", -1f), ("Right", 1f) })
                        list.Add(new GaitSpec { name = $"{gait}{angle}{side}", duration = 0.6f + angle / 300f, startSpeed = speed, endSpeed = speed, turnDegrees = sign * angle });
            // Without these the search can only reach a new speed by jumping between loops, and can only
            // reverse along an arc, while the wanted trajectory slows down and comes straight back.
            foreach (var (from, to, fromSpeed, toSpeed) in new[] { ("Walk", "Jog", Walk, Jog), ("Jog", "Run", Jog, Run), ("Walk", "Run", Walk, Run) })
            {
                list.Add(new GaitSpec { name = $"{from}To{to}", duration = 0.9f, startSpeed = fromSpeed, endSpeed = toSpeed });
                list.Add(new GaitSpec { name = $"{to}To{from}", duration = 0.9f, startSpeed = toSpeed, endSpeed = fromSpeed });
            }
            foreach (var (gait, fromSpeed, toSpeed) in new[] { ("Walk", Walk, Walk), ("WalkToJog", Walk, Jog), ("Jog", Jog, Jog) })
                foreach (var (side, sign) in new[] { ("Left", -1f), ("Right", 1f) })
                    list.Add(new GaitSpec { name = $"{gait}Pivot180{side}", duration = 1.1f, startSpeed = fromSpeed, endSpeed = toSpeed, turnDegrees = sign * 180f, pivot = true });
            return list;
        }

        public static AnimationClip Generate(ProceduralRig rig, GaitSpec spec)
        {
            var roles = rig.roles;
            float k = roles.scale;
            var curves = new Dictionary<string, AnimationCurve[]>();
            var positions = new Dictionary<string, AnimationCurve[]>();
            var rest = new Dictionary<string, Quaternion>();
            foreach (var pair in rig.Bones) rest[pair.Key] = pair.Value.localRotation;

            float thigh = rig[roles.left.lowerLeg].localPosition.magnitude;
            float shin = rig[roles.left.foot].localPosition.magnitude;
            float hipOffset = rig[roles.left.upperLeg].localPosition.y; // below the hips
            float ankle = rig[roles.hips].position.y + hipOffset - thigh - shin;
            ankle -= rig.gameObject.transform.position.y;

            void Key(Dictionary<string, AnimationCurve[]> into, string bone, float time, params float[] values)
            {
                if (!into.TryGetValue(bone, out var c))
                {
                    c = into[bone] = new AnimationCurve[values.Length];
                    for (int i = 0; i < values.Length; i++) c[i] = new AnimationCurve();
                }
                for (int i = 0; i < values.Length; i++) c[i].AddKey(time, values[i]);
            }
            var previous = new Dictionary<string, Quaternion>();
            void Rotate(string bone, float time, Quaternion local)
            {
                // Keep neighbouring keys on the same side of the quaternion sphere.
                if (previous.TryGetValue(bone, out var p) && Quaternion.Dot(p, local) < 0)
                    local = new Quaternion(-local.x, -local.y, -local.z, -local.w);
                previous[bone] = local;
                Key(curves, bone, time, local.x, local.y, local.z, local.w);
            }

            int frames = Mathf.Max(2, Mathf.RoundToInt(spec.duration * Rate));
            var rootPosition = Vector3.zero;
            float phase = 0f, step = spec.duration / frames;
            for (int f = 0; f <= frames; f++)
            {
                float u = f / (float)frames, time = u * spec.duration;
                spec.At(u, out float speed, out float yaw);
                float cycle = GaitSpec.Cycle(Mathf.Max(speed, 0.6f));
                if (f > 0)
                {
                    if (!spec.inPlace) rootPosition += Quaternion.Euler(0, yaw, 0) * Vector3.forward * (speed * step);
                    phase += step / cycle;
                }
                float run = Mathf.InverseLerp(2f, 3.5f, speed);
                float moving = Mathf.Clamp01(speed / 0.8f);
                float stance = Mathf.Lerp(0.6f, 0.4f, run);
                float breathe = Mathf.Sin(time * Mathf.PI * 2f / 2f);

                Key(positions, roles.root, time, rootPosition.x, rootPosition.y, rootPosition.z);
                Rotate(roles.root, time, Quaternion.Euler(0, yaw, 0));

                float crouch = Mathf.Lerp(0.035f, 0.1f, run) * k;
                float bob = Mathf.Lerp(0.015f, 0.04f, run) * k * Mathf.Cos(phase * Mathf.PI * 4f) * moving
                    + 0.004f * k * breathe * (1f - moving);
                float hipsHeight = ankle + thigh + shin - hipOffset - crouch - bob;
                Key(positions, roles.hips, time, 0, hipsHeight, 0);
                float lean = Mathf.Lerp(3f, 12f, run) * moving;
                Rotate(roles.hips, time, rest[roles.hips] * Quaternion.Euler(lean * 0.4f, 6f * moving * Mathf.Sin(phase * Mathf.PI * 2f), 0));
                for (int i = 0; i < roles.spine.Length; i++)
                    Rotate(roles.spine[i], time, rest[roles.spine[i]] *
                        Quaternion.Euler(lean * 0.6f / roles.spine.Length + 0.5f * breathe, -9f * moving * Mathf.Sin(phase * Mathf.PI * 2f) / roles.spine.Length, 0));
                Rotate(roles.head, time, rest[roles.head] * Quaternion.Euler(-lean * 0.5f, 0, 0));

                foreach (var (side, offset) in new[] { (roles.left, 0f), (roles.right, 0.5f) })
                {
                    // Foot path relative to the hip, in the sagittal plane.
                    float p = Mathf.Repeat(phase + offset, 1f);
                    float travel = speed * cycle; // root travel per cycle
                    float front = travel * stance * 0.5f;
                    float z, lift = 0f;
                    if (p < stance) z = front - travel * p; // planted: still in the world
                    else
                    {
                        float swing = (p - stance) / (1f - stance);
                        z = Mathf.Lerp(front - travel * stance, front, Smooth(swing));
                        lift = Mathf.Sin(swing * Mathf.PI) * Mathf.Lerp(0.09f, 0.22f, run) * k * moving;
                    }
                    float dy = ankle + lift - (hipsHeight + hipOffset);
                    float reach = Mathf.Clamp(Mathf.Sqrt(dy * dy + z * z), Mathf.Abs(thigh - shin) + 0.001f, thigh + shin - 0.001f);
                    float aim = Mathf.Atan2(z, -dy);
                    float bend = Mathf.Acos(Mathf.Clamp((thigh * thigh + reach * reach - shin * shin) / (2 * thigh * reach), -1, 1));
                    float knee = Mathf.PI - Mathf.Acos(Mathf.Clamp((thigh * thigh + shin * shin - reach * reach) / (2 * thigh * shin), -1, 1));
                    float hip = (aim + bend) * Mathf.Rad2Deg, kneeDegrees = knee * Mathf.Rad2Deg;
                    var hipsTilt = Quaternion.Inverse(Quaternion.Euler(lean * 0.4f, 6f * moving * Mathf.Sin(phase * Mathf.PI * 2f), 0));
                    Rotate(side.upperLeg, time, hipsTilt * Quaternion.Euler(-hip, 0, 0));
                    Rotate(side.lowerLeg, time, Quaternion.Euler(kneeDegrees, 0, 0));
                    Rotate(side.foot, time, Quaternion.Euler(hip - kneeDegrees, 0, 0));

                    // Arms swing against the legs and hang from the shoulders (T- or A-pose rest).
                    float x = side == roles.left ? -1f : 1f;
                    float swingArm = -Mathf.Cos((phase + offset) * Mathf.PI * 2f) * Mathf.Lerp(18f, 40f, run) * moving;
                    var parentSpace = rig[side.upperArm].parent.rotation; // identity at rest
                    var hang = Quaternion.Euler(-swingArm, 0, 0) * Quaternion.Euler(0, 0, -78f * x);
                    Rotate(side.upperArm, time, Quaternion.Inverse(parentSpace) * hang);
                    float elbow = Mathf.Lerp(12f, 75f, run) + Mathf.Max(0, swingArm) * 0.4f;
                    // The forearm runs along local x; bending it forward turns about the hanging arm's side axis.
                    Rotate(side.lowerArm, time, Quaternion.Euler(0, -elbow * x, 0));
                }
            }

            var clip = new AnimationClip { name = rig.gameObject.name + "_" + spec.name, frameRate = Rate };
            foreach (var pair in curves)
            {
                string path = rig.Path(pair.Key);
                string[] axes = { "x", "y", "z", "w" };
                for (int i = 0; i < 4; i++) clip.SetCurve(path, typeof(Transform), "localRotation." + axes[i], pair.Value[i]);
            }
            foreach (var pair in positions)
            {
                string path = rig.Path(pair.Key);
                string[] axes = { "x", "y", "z" };
                for (int i = 0; i < 3; i++) clip.SetCurve(path, typeof(Transform), "localPosition." + axes[i], pair.Value[i]);
            }
            var settings = UnityEditor.AnimationUtility.GetAnimationClipSettings(clip);
            settings.loopTime = spec.loop;
            settings.stopTime = spec.duration;
            UnityEditor.AnimationUtility.SetAnimationClipSettings(clip, settings);
            return clip;
        }

        static float Smooth(float u) => u * u * (3f - 2f * u);
    }
}

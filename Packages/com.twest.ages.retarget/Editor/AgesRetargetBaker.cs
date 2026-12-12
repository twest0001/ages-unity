// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Retargets a clip offline.</summary>
    public static unsafe class AgesRetargetBaker
    {
        /// <summary>
        /// Plays the source clip on the source skeleton, retargets every frame and
        /// returns a generic AnimationClip for the target skeleton. Root motion is
        /// scaled by the two pelvis heights and written to the target's top bone.
        /// </summary>
        public static AnimationClip BakeAnimationClip(AgesRetargeter retargeter, AnimationClip source, float sampleRate = 0,
            string sourceRootMotionBone = null)
        {
            if (retargeter == null || !retargeter.IsCooked) throw new InvalidOperationException("cook the retargeter first");
            if (source == null) throw new ArgumentNullException(nameof(source));
            var from = retargeter.sourceRig.skeleton;
            var to = retargeter.targetRig.skeleton;
            if (sampleRate <= 0) sampleRate = source.frameRate > 0 ? source.frameRate : 30;
            int frames = Mathf.Max(1, Mathf.RoundToInt(source.length * sampleRate)) + 1;
            int n = to.BoneCount;

            float sourceHeight = RestHeight(from, retargeter.sourceRig.retargetRoot);
            float targetHeight = RestHeight(to, retargeter.targetRig.retargetRoot);
            float rootScale = sourceHeight > 0.01f && targetHeight > 0.01f ? targetHeight / sourceHeight : 1f;

            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, retargeter);
            var desc = new AgesRetargetInstanceDesc
            {
                size = (uint)sizeof(AgesRetargetInstanceDesc),
                version = AgesRetargetH.AGES_RETARGET_INSTANCE_DESC_VERSION,
                retargeter = retargeter.Id,
            };
            AgesRetargetInstance instance;
            library.Complete();
            AgesCore.Check(library.Api.retarget_create(library.Context, &desc, &instance), "retarget_create");

            using var sourceModel = new NativeArray<AgesTransform>(from.BoneCount, Allocator.TempJob);
            using var targetLocal = new NativeArray<AgesTransform>(n, Allocator.TempJob);
            var positions = new Vector3[frames, n];
            var rotations = new Quaternion[frames, n];
            try
            {
                using var sampler = new PoseSampler(from, source);
                int motionBone = PoseSampler.MotionBone(from, sourceRootMotionBone);
                var rootPosition = Vector3.zero;
                var rootRotation = Quaternion.identity;
                for (int f = 0; f < frames; f++)
                {
                    float time = Mathf.Min(source.length - 1e-5f, f / sampleRate);
                    sampler.AdvanceTo(time, out var deltaPosition, out var deltaRotation);
                    rootPosition += deltaPosition;
                    rootRotation = deltaRotation * rootRotation;

                    // Root motion carried by a bone: take it out of the pose here, put it back on the target.
                    var undo = Quaternion.identity;
                    if (motionBone > 0)
                    {
                        sampler.BoneMotion(from, motionBone, out rootPosition, out rootRotation);
                        undo = Quaternion.Inverse(rootRotation);
                    }
                    var space = sampler.Instance.transform;
                    var inverse = Quaternion.Inverse(space.rotation);
                    var model = sourceModel;
                    model[0] = AgesPose.Identity;
                    for (int b = 1; b < from.BoneCount; b++)
                    {
                        var bone = sampler.Bones[b];
                        model[b] = bone == null
                            ? AgesPose.Identity
                            : motionBone > 0
                                ? AgesPose.Make(undo * (space.InverseTransformPoint(bone.position) - rootPosition),
                                    undo * (inverse * bone.rotation), Vector3.one)
                                : AgesPose.Make(space.InverseTransformPoint(bone.position), inverse * bone.rotation, Vector3.one);
                    }
                    Run(library, instance, (AgesTransform*)model.GetUnsafeReadOnlyPtr(), (AgesTransform*)targetLocal.GetUnsafePtr(),
                        1f / sampleRate, f == 0);

                    for (int b = 1; b < n; b++)
                    {
                        var p = (Vector3)AgesPose.Position(targetLocal[b]);
                        var r = (Quaternion)AgesPose.Rotation(targetLocal[b]);
                        if (to.parents[b] == 0) // carries the root motion
                        {
                            p = rootPosition * rootScale + rootRotation * p;
                            r = rootRotation * r;
                        }
                        if (f > 0 && Quaternion.Dot(rotations[f - 1, b], r) < 0) r = new Quaternion(-r.x, -r.y, -r.z, -r.w);
                        positions[f, b] = p;
                        rotations[f, b] = r;
                    }
                }
            }
            finally
            {
                library.Complete();
                library.Api.retarget_destroy(library.Context, instance);
            }
            return Write(to, source, retargeter, positions, rotations, sampleRate);
        }

        static void Run(Ages.SystemHandle<AgesRetargetApi> library, AgesRetargetInstance instance,
            AgesTransform* source, AgesTransform* target, float dt, bool reset)
        {
            uint zero = 0;
            var frame = new AgesRetargetFrame
            {
                size = (uint)sizeof(AgesRetargetFrame),
                version = AgesRetargetH.AGES_RETARGET_FRAME_VERSION,
                dt = dt,
                flags = AgesRetargetH.AGES_RETARGET_FRAME_OUT_LOCAL | (reset ? AgesRetargetH.AGES_RETARGET_FRAME_RESET : 0u),
                instances = &instance,
                instance_count = 1,
                source_poses = source,
                source_offsets = &zero,
                target_poses = target,
                target_offsets = &zero,
            };
            library.Api.retarget_run_range(library.Context, &frame, 0, 1, 0);
        }

        static float RestHeight(AgesSkeleton skeleton, string bone)
        {
            int i = skeleton.FindBone(bone);
            if (i < 0) return 0;
            var p = Vector3.zero;
            for (; i > 0; i = skeleton.parents[i])
            {
                var rest = skeleton.restPose[i];
                p = rest.rotation * Vector3.Scale(rest.scale, p) + rest.position;
            }
            return p.y;
        }

        static AnimationClip Write(AgesSkeleton to, AnimationClip source, AgesRetargeter retargeter,
            Vector3[,] positions, Quaternion[,] rotations, float sampleRate)
        {
            int frames = positions.GetLength(0);
            var clip = new AnimationClip { name = source.name + " (" + retargeter.name + ")", frameRate = sampleRate };
            string[] axes = { "x", "y", "z", "w" };
            for (int b = 1; b < to.BoneCount; b++)
            {
                string path = to.bonePaths[b];
                var rest = to.restPose[b];
                bool moves = to.parents[b] == 0;
                for (int f = 0; f < frames && !moves; f++) moves = (positions[f, b] - (Vector3)rest.position).sqrMagnitude > 1e-10f;
                for (int c = 0; c < 4; c++)
                {
                    var keys = new Keyframe[frames];
                    for (int f = 0; f < frames; f++) keys[f] = new Keyframe(Mathf.Min(f / sampleRate, source.length), rotations[f, b][c]);
                    clip.SetCurve(path, typeof(Transform), "localRotation." + axes[c], Linear(keys));
                }
                if (!moves) continue;
                for (int c = 0; c < 3; c++)
                {
                    var keys = new Keyframe[frames];
                    for (int f = 0; f < frames; f++) keys[f] = new Keyframe(Mathf.Min(f / sampleRate, source.length), positions[f, b][c]);
                    clip.SetCurve(path, typeof(Transform), "localPosition." + axes[c], Linear(keys));
                }
            }
            var settings = AnimationUtility.GetAnimationClipSettings(source);
            var own = AnimationUtility.GetAnimationClipSettings(clip);
            own.loopTime = settings.loopTime;
            own.stopTime = source.length;
            AnimationUtility.SetAnimationClipSettings(clip, own);
            return clip;
        }

        static AnimationCurve Linear(Keyframe[] keys)
        {
            var curve = new AnimationCurve(keys);
            for (int i = 0; i < keys.Length; i++)
            {
                AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
            }
            return curve;
        }
    }
}

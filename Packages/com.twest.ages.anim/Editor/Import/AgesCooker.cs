// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ages.Anim;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Anim.EditorTools
{
    /// <summary>
    /// Cooks authoring assets through the loaded native libraries (DESIGN 9.2, 9.5).
    /// Every cooker is deterministic: the same inputs give the same bytes.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesCooker
    {
        public static ulong IdOf(UnityEngine.Object asset)
        {
            string path = AssetDatabase.GetAssetPath(asset);
            string guid = string.IsNullOrEmpty(path) ? null : AssetDatabase.AssetPathToGUID(path);
            // Assets made in memory (tests, samples before saving) get a stable-enough name id.
            return AgesCookedAsset.IdFromString(string.IsNullOrEmpty(guid) ? "mem:" + asset.name + ":" + asset.GetEntityId() : guid);
        }

        public static string SourceHash(UnityEngine.Object source)
        {
            string path = AssetDatabase.GetAssetPath(source);
            return string.IsNullOrEmpty(path) ? "scene:" + (source ? source.name : "none") : AssetDatabase.GetAssetDependencyHash(path).ToString();
        }

        /// <summary>Hash of an asset's settings and sources; differs when it needs a recook.</summary>
        public static string InputHash(AgesCookedAsset asset)
        {
            var text = new System.Text.StringBuilder();
            switch (asset)
            {
                case AgesSkeleton s:
                    text.Append(SourceHash(s.source)).Append(SourceHash(s.avatar));
                    break;
                case AgesClip c:
                    text.Append(SourceHash(c.source)).Append(c.skeleton ? c.skeleton.ContentHash : 0).Append('|')
                        .Append(c.sampleRate).Append('|').Append((int)c.rootMotion).Append('|').Append(c.rootMotionBone).Append('|').Append((int)c.compression)
                        .Append('|').Append(c.maxError).Append('|').Append(c.shellDistance);
                    foreach (var w in c.windows) text.Append(JsonUtility.ToJson(w));
                    break;
                case AgesBoneMask m:
                    text.Append(m.skeleton ? m.skeleton.ContentHash : 0).Append(SourceHash(m.avatarMask));
                    if (!m.avatarMask)
                        foreach (var w in m.weights) text.Append(w).Append(',');
                    break;
                default:
                    // Each package answers for its own asset types and returns null for the rest.
                    if (CustomInputHash != null)
                        foreach (Func<AgesCookedAsset, string> hash in CustomInputHash.GetInvocationList())
                            if (hash(asset) is string own) return own;
                    return "";
            }
            return AgesCookedAsset.IdFromString(text.ToString()).ToString("x16");
        }

        /// <summary>Input hashes and cookers of asset types from other packages (rigs, databases).</summary>
        public static event Func<AgesCookedAsset, string> CustomInputHash;
        static readonly Dictionary<Type, Action<AgesCookedAsset>> s_Cookers = new Dictionary<Type, Action<AgesCookedAsset>>
        {
            { typeof(AgesSkeleton), a => CookSkeleton((AgesSkeleton)a) },
            { typeof(AgesClip), a => CookClip((AgesClip)a) },
            { typeof(AgesBoneMask), a => CookMask((AgesBoneMask)a) },
        };

        public static void RegisterCooker(Type type, Action<AgesCookedAsset> cook) => s_Cookers[type] = cook;

        public static bool IsStale(AgesCookedAsset asset) => !asset.IsCooked || asset.InputHash != InputHash(asset);

        /// <summary>Cooks one asset (dependencies first when stale). Records errors on the asset.</summary>
        public static bool Cook(AgesCookedAsset asset)
        {
            try
            {
                var dependencies = new List<AgesCookedAsset>();
                asset.CollectDependencies(dependencies);
                foreach (var d in dependencies)
                    if (IsStale(d) && !Cook(d))
                        throw new InvalidOperationException($"{d.name} failed to cook: {d.CookError}");
                if (!s_Cookers.TryGetValue(asset.GetType(), out var cooker))
                    throw new InvalidOperationException("no cooker for " + asset.GetType().Name);
                cooker(asset);
                EditorUtility.SetDirty(asset);
                return true;
            }
            catch (Exception e)
            {
                asset.SetCookError(e.Message);
                EditorUtility.SetDirty(asset);
                Debug.LogError($"[ages] cooking {asset.name}: {e.Message}", asset);
                return false;
            }
        }

        /// <summary>Stores a cooked blob; assets that changed id or bytes are re-registered on next use.</summary>
        public static void Store(AgesCookedAsset asset, byte[] blob, SystemHandle library)
        {
            ulong id = IdOf(asset);
            if (library != null && AgesAssets.IsRegistered(library, id)) AgesAssets.Unregister(library, id);
            asset.SetCooked(blob, id, InputHash(asset));
        }

        // ---- skeleton -------------------------------------------------------------------------

        static void CookSkeleton(AgesSkeleton s)
        {
            if (s.source == null) throw new InvalidOperationException("set Source to a model prefab or hierarchy root");
            var root = s.source.transform;
            var bones = CollectBones(root);
            if (bones.Count < 2) throw new InvalidOperationException($"{s.source.name} has no child transforms to use as bones");
            if (bones.Count > (int)AgesAnimTypesH.AGES_ANIM_MAX_BONES)
                throw new InvalidOperationException($"{bones.Count} bones; the limit is {AgesAnimTypesH.AGES_ANIM_MAX_BONES}");

            var rest = new Dictionary<string, SkeletonBone>();
            if (s.avatar != null && s.avatar.isHuman)
                foreach (var b in s.avatar.humanDescription.skeleton) rest.TryAdd(b.name, b);

            int n = bones.Count;
            var names = new string[n];
            var paths = new string[n];
            var parents = new int[n];
            var pose = new AgesRestPose[n];
            var index = new Dictionary<Transform, int>();
            var used = new HashSet<string>();
            for (int i = 0; i < n; i++)
            {
                var t = bones[i];
                index[t] = i;
                string name = i == 0 ? "AgesRoot" : t.name;
                for (int k = 2; !used.Add(name); k++) name = t.name + " (" + k + ")";
                names[i] = name;
                paths[i] = i == 0 ? "" : AnimationUtility.CalculateTransformPath(t, root);
                parents[i] = i == 0 ? -1 : index[t.parent];
                if (i == 0)
                    pose[i] = new AgesRestPose { rotation = Quaternion.identity, scale = Vector3.one };
                else if (rest.TryGetValue(t.name, out var b))
                    pose[i] = new AgesRestPose { position = b.position, rotation = b.rotation, scale = b.scale };
                else
                    pose[i] = new AgesRestPose { position = t.localPosition, rotation = t.localRotation, scale = t.localScale };
            }
            s.boneNames = names;
            s.bonePaths = paths;
            s.parents = parents;
            s.restPose = pose;
            var library = AgesAnimLibrary.Handle;
            Store(s, CookSkeletonBlob(names, parents, pose), library);
        }

        /// <summary>The root, then the subtrees that hold bones, in pre-order (parents[i] &lt; i).</summary>
        static List<Transform> CollectBones(Transform root)
        {
            var skinned = root.GetComponentsInChildren<SkinnedMeshRenderer>(true);
            var tops = new HashSet<Transform>();
            var boneSet = new HashSet<Transform>();
            foreach (var smr in skinned)
            {
                if (smr.rootBone != null) boneSet.Add(smr.rootBone);
                foreach (var b in smr.bones) if (b != null) boneSet.Add(b);
            }
            foreach (var b in boneSet)
            {
                var t = b;
                while (t.parent != null && t.parent != root) t = t.parent;
                if (t.parent == root) tops.Add(t);
            }
            var result = new List<Transform> { root };
            void Visit(Transform t)
            {
                // Leaf objects that only draw something (mesh parts, props) are not bones.
                if (t.childCount == 0 && t.GetComponent<Renderer>() != null && !boneSet.Contains(t)) return;
                result.Add(t);
                foreach (Transform c in t) Visit(c);
            }
            foreach (Transform c in root)
                if (tops.Count == 0 || tops.Contains(c)) Visit(c);
            return result;
        }

        public static byte[] CookSkeletonBlob(string[] names, int[] parents, AgesRestPose[] pose)
        {
            int n = names.Length;
            var refs = new AgesTransform[n];
            for (int i = 0; i < n; i++) refs[i] = AgesPose.Make(pose[i].position, pose[i].rotation, pose[i].scale);
            using var nameArray = new Utf8Array(names);
            var library = AgesAnimLibrary.Handle;
            fixed (int* p = parents)
            fixed (AgesTransform* r = refs)
            {
                var desc = new AgesSkeletonDesc
                {
                    size = (uint)sizeof(AgesSkeletonDesc),
                    version = AgesAnimTypesH.AGES_SKELETON_DESC_VERSION,
                    bone_count = (uint)n,
                    parents = p,
                    names = nameArray.Pointers,
                    ref_local = r,
                };
                var d = desc;
                return AgesCook.Run("skeleton_cook", w =>
                {
                    var local = d;
                    return library.Api.skeleton_cook(library.Context, &local, w);
                });
            }
        }

        /// <summary>NUL-terminated UTF-8 strings plus the char** over them.</summary>
        public sealed class Utf8Array : IDisposable
        {
            readonly List<IntPtr> _strings = new List<IntPtr>();
            public readonly byte** Pointers;

            public Utf8Array(IReadOnlyList<string> text)
            {
                Pointers = (byte**)Marshal.AllocHGlobal(sizeof(byte*) * Math.Max(1, text.Count));
                for (int i = 0; i < text.Count; i++)
                {
                    var bytes = AgesCore.Utf8(text[i]);
                    var p = Marshal.AllocHGlobal(bytes.Length);
                    Marshal.Copy(bytes, 0, p, bytes.Length);
                    _strings.Add(p);
                    Pointers[i] = (byte*)p;
                }
            }

            public void Dispose()
            {
                foreach (var p in _strings) Marshal.FreeHGlobal(p);
                Marshal.FreeHGlobal((IntPtr)Pointers);
            }
        }

        // ---- clip -----------------------------------------------------------------------------

        static void CookClip(AgesClip c)
        {
            if (c.source == null) throw new InvalidOperationException("set Source to an AnimationClip");
            if (c.skeleton == null) throw new InvalidOperationException("set Skeleton");
            if (c.source.legacy) throw new InvalidOperationException("legacy clips are not supported; use a Mecanim clip");
            var bake = Bake(c);

            var events = new List<AgesClipEvent>();
            foreach (var e in AnimationUtility.GetAnimationEvents(c.source))
                events.Add(new AgesClipEvent
                {
                    start_time = e.time, end_time = e.time, kind = AgesAnimTypesH.AGES_CLIP_EVENT_MARKER,
                    name_id = AgesCore.NameId(e.functionName),
                });
            foreach (var w in c.windows) events.Add(ToEvent(w, c.skeleton, bake.duration));
            events.Sort((a, b) => a.start_time.CompareTo(b.start_time));

            Store(c, CookClipBlob(c, bake, events.ToArray()), AgesAnimLibrary.Handle);
            c.SetBakeInfo(bake.duration, bake.frameCount, c.source.isLooping, bake.curveNames);
        }

        static AgesClipEvent ToEvent(AgesClipWindow w, AgesSkeleton skeleton, float duration)
        {
            var e = new AgesClipEvent
            {
                start_time = Mathf.Clamp(w.start, 0, duration),
                end_time = Mathf.Clamp(Mathf.Max(w.start, w.end), 0, duration),
                kind = (int)w.kind,
                name_id = AgesCore.NameId(w.name),
            };
            if (w.kind == AgesWindowKind.Marker || w.kind == AgesWindowKind.Sync) e.end_time = e.start_time;
            switch (w.kind)
            {
                case AgesWindowKind.Warp:
                    e.@params[0] = (int)w.warpMode;
                    e.@params[1] = (int)w.warpFlags;
                    float third = w.warpMode == AgesWarpMode.Scale ? w.translationScale : w.rotationTimeMultiplier;
                    e.@params[2] = third <= 0 ? 1f : third;
                    e.@params[3] = w.maxRotationRate * Mathf.Deg2Rad;
                    break;
                case AgesWindowKind.MotionMatchingCost:
                    e.@params[0] = w.costAddend;
                    break;
                case AgesWindowKind.Contact:
                    int bone = skeleton.FindBone(w.contactBone);
                    if (bone < 0) throw new InvalidOperationException($"contact window: no bone '{w.contactBone}'");
                    e.@params[0] = bone;
                    break;
            }
            return e;
        }

        /// <summary>Frames sampled by Unity's own animation evaluation, so Humanoid and Generic share one path.</summary>
        public sealed class BakeResult
        {
            public AgesTransform[] frames;
            public int frameCount;
            public float sampleRate;
            public float duration;
            public string[] curveNames;
            public float[] curves;
        }

        public static BakeResult Bake(AgesClip c)
        {
            var skeleton = c.skeleton;
            float length = c.source.length;
            float rate = c.sampleRate > 0 ? c.sampleRate : c.source.frameRate;
            int frameCount = Mathf.Max(1, Mathf.RoundToInt(length * rate) + 1);
            if (frameCount > 1) rate = (frameCount - 1) / length;
            int bones = skeleton.BoneCount;
            int motionBone = PoseSampler.MotionBone(skeleton, c.rootMotionBone);
            var result = new BakeResult
            {
                frames = new AgesTransform[frameCount * bones],
                frameCount = frameCount,
                sampleRate = rate,
                duration = (frameCount - 1) / rate,
            };

            using (var sampler = new PoseSampler(skeleton, c.source))
            {
                Vector3 rootPosition = Vector3.zero;
                Quaternion rootRotation = Quaternion.identity;
                for (int f = 0; f < frameCount; f++)
                {
                    // Stop just short of the end so a looping clip does not wrap to frame 0.
                    float time = f == 0 ? 0 : Mathf.Min(f / rate, length - 1e-5f);
                    sampler.AdvanceTo(time, out var deltaPosition, out var deltaRotation);
                    if (c.rootMotion != AgesRootMotionMode.InPlace)
                    {
                        if (motionBone > 0) sampler.BoneMotion(skeleton, motionBone, out rootPosition, out rootRotation);
                        else
                        {
                            rootPosition += deltaPosition;
                            rootRotation = deltaRotation * rootRotation;
                        }
                    }
                    int at = f * bones;
                    result.frames[at] = AgesPose.Make(rootPosition, rootRotation.normalized, Vector3.one);
                    for (int b = 1; b < bones; b++)
                    {
                        var t = sampler.Bones[b];
                        result.frames[at + b] = t != null && b != motionBone ? AgesPose.Make(t)
                            : AgesPose.Make(skeleton.restPose[b].position, skeleton.restPose[b].rotation, skeleton.restPose[b].scale);
                    }
                }
            }

            var curves = new List<(string name, AnimationCurve curve)>();
            foreach (var binding in AnimationUtility.GetCurveBindings(c.source))
                if (binding.type == typeof(Animator) && binding.path.Length == 0 && IsUserCurve(binding.propertyName))
                    curves.Add((binding.propertyName, AnimationUtility.GetEditorCurve(c.source, binding)));
            result.curveNames = curves.ConvertAll(x => x.name).ToArray();
            result.curves = new float[frameCount * curves.Count];
            for (int f = 0; f < frameCount; f++)
                for (int k = 0; k < curves.Count; k++)
                    result.curves[f * curves.Count + k] = curves[k].curve.Evaluate(Mathf.Min(f / rate, length));
            return result;
        }

        /// <summary>Animator bindings that are muscle, root or IK-goal channels are not user curves.</summary>
        static bool IsUserCurve(string name)
        {
            if (name.StartsWith("RootT", StringComparison.Ordinal) || name.StartsWith("RootQ", StringComparison.Ordinal) ||
                name.StartsWith("MotionT", StringComparison.Ordinal) || name.StartsWith("MotionQ", StringComparison.Ordinal)) return false;
            if (name.StartsWith("LeftHand.", StringComparison.Ordinal) || name.StartsWith("RightHand.", StringComparison.Ordinal)) return false;
            foreach (var goal in new[] { "LeftFoot", "RightFoot", "LeftHand", "RightHand" })
                if (name.StartsWith(goal + "T.", StringComparison.Ordinal) || name.StartsWith(goal + "Q.", StringComparison.Ordinal)) return false;
            return Array.IndexOf(HumanTrait.MuscleName, name) < 0;
        }

        static byte[] CookClipBlob(AgesClip c, BakeResult bake, AgesClipEvent[] events)
        {
            var library = AgesAnimLibrary.Handle;
            // The cooker needs its skeleton registered; use an id of its own so a running scene is untouched.
            ulong skeletonId = AgesCookedAsset.IdFromString("cook:" + c.skeleton.Id.ToString("x16") + c.skeleton.ContentHash);
            AgesAssets.RegisterBytes(library, skeletonId, c.skeleton.Blob, c.skeleton.name);
            try
            {
                using var names = new Utf8Array(bake.curveNames);
                var frames = GCHandle.Alloc(bake.frames, GCHandleType.Pinned);
                var curves = GCHandle.Alloc(bake.curves, GCHandleType.Pinned);
                var eventPin = GCHandle.Alloc(events, GCHandleType.Pinned);
                try
                {
                    var desc = new AgesClipDesc
                    {
                        size = (uint)sizeof(AgesClipDesc),
                        version = AgesAnimTypesH.AGES_CLIP_DESC_VERSION,
                        frame_count = (uint)bake.frameCount,
                        track_count = (uint)c.skeleton.BoneCount,
                        sample_rate = bake.sampleRate,
                        flags = c.source.isLooping ? AgesAnimTypesH.AGES_CLIP_LOOPING : 0,
                        frames = (AgesTransform*)frames.AddrOfPinnedObject(),
                        curve_count = (uint)bake.curveNames.Length,
                        event_count = (uint)events.Length,
                        curve_names = bake.curveNames.Length > 0 ? names.Pointers : null,
                        curve_values = bake.curveNames.Length > 0 ? (float*)curves.AddrOfPinnedObject() : null,
                        events = events.Length > 0 ? (AgesClipEvent*)eventPin.AddrOfPinnedObject() : null,
                        root_motion_bone = c.rootMotion == AgesRootMotionMode.InPlace ? AgesAnimTypesH.AGES_ANIM_NO_BONE : 0,
                        root_motion_mode = (int)c.rootMotion,
                        compression = (int)c.compression,
                        max_error = c.maxError,
                        shell_distance = c.shellDistance,
                    };
                    return AgesCook.Run("clip_cook", w =>
                    {
                        var local = desc;
                        return library.Api.clip_cook(library.Context, skeletonId, &local, w);
                    });
                }
                finally
                {
                    frames.Free();
                    curves.Free();
                    eventPin.Free();
                }
            }
            finally { AgesAssets.Unregister(library, skeletonId); }
        }

        // ---- bone mask --------------------------------------------------------------------------

        static void CookMask(AgesBoneMask m)
        {
            if (m.skeleton == null) throw new InvalidOperationException("set Skeleton");
            int n = m.skeleton.BoneCount;
            if (m.avatarMask != null) m.weights = WeightsFrom(m.avatarMask, m.skeleton);
            if (m.weights.Length != n) Array.Resize(ref m.weights, n);
            var library = AgesAnimLibrary.Handle;
            ulong skeletonId = AgesCookedAsset.IdFromString("cook:" + m.skeleton.Id.ToString("x16") + m.skeleton.ContentHash);
            AgesAssets.RegisterBytes(library, skeletonId, m.skeleton.Blob, m.skeleton.name);
            try
            {
                var weights = m.weights;
                Store(m, AgesCook.Run("mask_cook", w =>
                {
                    fixed (float* p = weights) return library.Api.mask_cook(library.Context, skeletonId, p, (uint)n, w);
                }), library);
            }
            finally { AgesAssets.Unregister(library, skeletonId); }
        }

        /// <summary>Per-bone weights of an AvatarMask: its transform list, else its Humanoid body parts.</summary>
        public static float[] WeightsFrom(AvatarMask mask, AgesSkeleton skeleton)
        {
            var weights = new float[skeleton.BoneCount];
            if (mask.transformCount > 0)
            {
                for (int i = 0; i < mask.transformCount; i++)
                {
                    int bone = Array.IndexOf(skeleton.bonePaths, mask.GetTransformPath(i));
                    if (bone >= 0 && mask.GetTransformActive(i)) weights[bone] = 1;
                }
                return weights;
            }
            if (skeleton.avatar == null || !skeleton.avatar.isHuman)
                throw new InvalidOperationException("the AvatarMask has no transforms and the skeleton has no Humanoid avatar");
            foreach (var human in skeleton.avatar.humanDescription.human)
            {
                if (!Enum.TryParse(human.humanName.Replace(" ", ""), out HumanBodyBones hb)) continue;
                int bone = skeleton.FindBone(human.boneName);
                if (bone >= 0 && mask.GetHumanoidBodyPartActive(BodyPart(hb))) weights[bone] = 1;
            }
            return weights;
        }

        static AvatarMaskBodyPart BodyPart(HumanBodyBones b)
        {
            string n = b.ToString();
            if (n.Contains("Thumb") || n.Contains("Index") || n.Contains("Middle") || n.Contains("Ring") || n.Contains("Little"))
                return n.StartsWith("Left", StringComparison.Ordinal) ? AvatarMaskBodyPart.LeftFingers : AvatarMaskBodyPart.RightFingers;
            if (n.StartsWith("Left", StringComparison.Ordinal))
                return n.Contains("Leg") || n.Contains("Foot") || n.Contains("Toe") ? AvatarMaskBodyPart.LeftLeg : AvatarMaskBodyPart.LeftArm;
            if (n.StartsWith("Right", StringComparison.Ordinal))
                return n.Contains("Leg") || n.Contains("Foot") || n.Contains("Toe") ? AvatarMaskBodyPart.RightLeg : AvatarMaskBodyPart.RightArm;
            if (b == HumanBodyBones.Head || b == HumanBodyBones.Neck || n.Contains("Eye") || n == "Jaw") return AvatarMaskBodyPart.Head;
            return AvatarMaskBodyPart.Body;
        }
    }
}

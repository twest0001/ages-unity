// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Collections;
using UnityEngine;

namespace Ages.Motion
{
    public enum AgesInertialMethod
    {
        Inertialize = AgesMotionDefsH.AGES_INERTIAL_METHOD_INERTIALIZE,
        DeadBlend = AgesMotionDefsH.AGES_INERTIAL_METHOD_DEAD_BLEND,
    }

    public enum AgesInertialSpace
    {
        Local = AgesMotionH.AGES_INERTIAL_SPACE_DEFAULT,
        World = AgesMotionH.AGES_INERTIAL_SPACE_WORLD,
        WorldRotation = AgesMotionH.AGES_INERTIAL_SPACE_WORLD_ROTATION,
    }

    /// <summary>
    /// Blends pose switches without a crossfade. On a Mecanim character, make the
    /// transition zero seconds long and call Request (or add Inertialize On Enter
    /// to the target state); the pose then eases from what was on screen.
    /// </summary>
    [AddComponentMenu("AGES/Motion/Inertialization")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.motion/Editor/Icons/AgesInertialization.png")]
    public sealed unsafe class AgesInertialization : MonoBehaviour
    {
        [Tooltip("Used by AGES characters without a skeleton of their own.")]
        public AgesSkeleton skeleton;
        [Tooltip("Blend method: inertialize eases out the pose difference, dead blend extrapolates the old pose.")]
        public AgesInertialMethod method = AgesInertialMethod.Inertialize;
        [Min(0), Tooltip("Seconds, when a request does not give one.")]
        public float defaultDuration = 0.25f;
        [Tooltip("Where the difference between the old and new pose is measured.")]
        public AgesInertialSpace defaultSpace = AgesInertialSpace.Local;
        [Tooltip("Bones that always follow the new pose exactly (e.g. IK targets, weapons).")]
        public List<string> excludedBones = new List<string>();

        readonly List<AgesInertializeRequest> _pending = new List<AgesInertializeRequest>();
        public AgesCharacter Character { get; private set; }
        public AgesInertializer Instance { get; private set; }
        internal int StageIndex = -1;
        /// <summary>True while a blend is running (as of the last frame).</summary>
        public bool IsBlending { get; internal set; }
        /// <summary>Requests made since the component was enabled.</summary>
        public int RequestCount { get; private set; }

        void OnEnable()
        {
            bool ready = TryGetComponent(out AgesCharacter c) ? c.skeleton != null : skeleton != null;
            if (Application.isPlaying && ready) Attach(AgesAnimationWorld.Instance);
        }

        void Start()
        {
            if (Application.isPlaying) Attach(AgesAnimationWorld.Instance);
        }

        void OnDisable() => Detach();

        /// <summary>Joins a world. Tests and tools call this in edit mode.</summary>
        public void Attach(AgesAnimationWorld world)
        {
            if (Instance.id != 0 || world == null) return;
            if (!TryGetComponent(out AgesCharacter character))
            {
                if (skeleton == null)
                {
                    Debug.LogError($"[ages] {name}: assign a skeleton", this);
                    return;
                }
                character = gameObject.AddComponent<AgesMecanimPose>();
                character.skeleton = skeleton;
            }
            if (!character.IsRegistered) character.Join(world);
            if (!character.IsRegistered) return;
            Character = character;

            var library = AgesMotionLibrary.Handle;
            var rig = character.skeleton;
            AgesAssets.Register(library, rig);
            var filtered = new List<int>();
            foreach (string bone in excludedBones)
            {
                int i = rig.FindBone(bone);
                if (i >= 0) filtered.Add(i);
                else Debug.LogWarning($"[ages] {name}: no bone '{bone}' in {rig.name}", this);
            }
            var filteredArray = filtered.ToArray();
            library.Complete();
            fixed (int* f = filteredArray)
            {
                // Defaults of the ages_motion_defs.h comments, in Unity's units (metres, radians).
                var settings = new AgesInertializerSettings
                {
                    size = (uint)sizeof(AgesInertializerSettings),
                    version = AgesMotionDefsH.AGES_INERTIALIZER_SETTINGS_VERSION,
                    method = (int)method,
                    default_duration = defaultDuration,
                    extrapolation_half_life = 1f,
                    extrapolation_half_life_min = 0.05f,
                    extrapolation_half_life_max = 1f,
                    max_translation_velocity = 5f,
                    max_rotation_velocity = 2f * Mathf.PI,
                    max_scale_velocity = 4f,
                    max_curve_velocity = 100f,
                    blend_time_multiplier = 1f,
                    default_ease = AgesAnimTypesH.AGES_EASE_LINEAR,
                };
                var desc = new AgesInertializerDesc
                {
                    size = (uint)sizeof(AgesInertializerDesc),
                    version = AgesMotionH.AGES_INERTIALIZER_DESC_VERSION,
                    skeleton = rig.Id,
                    settings = &settings,
                    filtered_bones = filteredArray.Length > 0 ? f : null,
                    filtered_bone_count = (uint)filteredArray.Length,
                    user_data = (ulong)GetEntityId().GetHashCode(),
                };
                AgesInertializer instance;
                AgesCore.Check(library.Api.inertializer_create(library.Context, &desc, &instance), "inertializer_create");
                Instance = instance;
            }
            Character.World.Stage<AgesInertializationStage>().Add(this);
        }

        void Detach()
        {
            if (Instance.id == 0) return;
            if (Character != null && Character.World != null)
                Character.World.Stage<AgesInertializationStage>().Remove(this);
            var library = AgesMotionLibrary.Handle;
            library.Complete();
            library.Api.inertializer_destroy(library.Context, Instance);
            Instance = default;
            _pending.Clear();
            IsBlending = false;
        }

        /// <summary>
        /// Blend from the pose on screen to whatever is posed from this frame on.
        /// Call it in the frame the animation switches. Several requests in one frame
        /// keep the shortest duration.
        /// </summary>
        public void Request(float duration = -1f) => Request(duration, defaultSpace);

        public void Request(float duration, AgesInertialSpace space, string debugTag = null)
        {
            if (Instance.id == 0) return;
            RequestCount++;
            _pending.Add(new AgesInertializeRequest
            {
                inst = Instance,
                duration = duration,
                space = (int)space,
                ease = -1,
                tag = string.IsNullOrEmpty(debugTag) ? 0u : AgesCore.NameId(debugTag),
            });
        }

        internal void TakeRequests(NativeList<AgesInertializeRequest> into)
        {
            foreach (var r in _pending) into.Add(r);
            _pending.Clear();
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Unity.Collections;
using UnityEngine;

namespace Ages.Retarget
{
    [Serializable]
    public sealed class AgesIKBinding
    {
        [AgesGoal] public string goal;
        [Tooltip("Where the goal goes. Empty = left where the animation puts it.")]
        public Transform target;
        [Range(0, 1)] public float positionWeight = 1f;
        [Range(0, 1)] public float rotationWeight = 1f;
    }

    /// <summary>
    /// Runs a rig's solvers on this character after its animation. Goals come from
    /// Transforms or from SetGoal.
    /// </summary>
    [AddComponentMenu("AGES/Retargeting and IK/IK")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.retarget/Editor/Icons/AgesIK.png")]
    public sealed unsafe class AgesIK : MonoBehaviour
    {
        [Tooltip("Rig asset that defines the chains, goals, and solvers to run.")]
        public AgesRig rig;
        [Range(0, 1)] public float weight = 1f;
        [Tooltip("Goals the solvers reach for, each bound to a transform or set from code.")]
        public List<AgesIKBinding> goals = new List<AgesIKBinding>();

        struct Override
        {
            public Vector3 position;
            public Quaternion rotation;
            public float positionWeight, rotationWeight;
        }

        readonly Dictionary<string, Override> _overrides = new Dictionary<string, Override>();
        public AgesCharacter Character { get; private set; }
        public AgesIkInstance Instance { get; private set; }

        /// <summary>A world-space goal set from code; it wins over the goal's Transform.</summary>
        public void SetGoal(string goal, Vector3 position, Quaternion rotation, float positionWeight = 1f, float rotationWeight = 1f) =>
            _overrides[goal] = new Override
            {
                position = position, rotation = rotation,
                positionWeight = positionWeight, rotationWeight = rotationWeight,
            };

        public void ClearGoal(string goal) => _overrides.Remove(goal);

        void OnEnable()
        {
            bool ready = rig != null && (!TryGetComponent(out AgesCharacter c) || c.skeleton != null);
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
            if (rig == null || !rig.IsCooked)
            {
                Debug.LogError($"[ages] {name}: {(rig == null ? "assign a rig" : rig.name + " is not cooked")}", this);
                return;
            }
            if (!TryGetComponent(out AgesCharacter character))
            {
                character = gameObject.AddComponent<AgesMecanimPose>();
                character.skeleton = rig.skeleton;
            }
            if (!character.IsRegistered) character.Join(world);
            if (!character.IsRegistered) return;
            if (character.skeleton.BoneCount != rig.skeleton.BoneCount)
            {
                Debug.LogError($"[ages] {name}: {rig.name} was made for {rig.skeleton.name}, not {character.skeleton.name}", this);
                return;
            }
            Character = character;

            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, rig);
            var desc = new AgesIkInstanceDesc
            {
                size = (uint)sizeof(AgesIkInstanceDesc),
                version = AgesRetargetH.AGES_IK_INSTANCE_DESC_VERSION,
                rig = rig.Id,
            };
            AgesIkInstance instance;
            library.Complete();
            AgesCore.Check(library.Api.ik_create(library.Context, &desc, &instance), "ik_create");
            Instance = instance;
            Character.World.Stage<AgesIKStage>().Add(this);
        }

        void Detach()
        {
            if (Instance.id == 0) return;
            if (Character != null && Character.World != null) Character.World.Stage<AgesIKStage>().Remove(this);
            var library = AgesRetargetLibrary.Handle;
            library.Complete();
            library.Api.ik_destroy(library.Context, Instance);
            Instance = default;
        }

        /// <summary>Appends this frame's goals; returns how many.</summary>
        internal int CollectGoals(NativeList<AgesIkGoal> into)
        {
            if (weight <= 0f) return 0;
            int n = 0;
            foreach (var binding in goals)
            {
                int index = rig.FindGoal(binding.goal);
                if (index < 0 || _overrides.ContainsKey(binding.goal) || binding.target == null) continue;
                binding.target.GetPositionAndRotation(out Vector3 p, out Quaternion r);
                into.Add(Goal(index, p, r, binding.positionWeight, binding.rotationWeight));
                n++;
            }
            foreach (var pair in _overrides)
            {
                int index = rig.FindGoal(pair.Key);
                if (index < 0) continue;
                var o = pair.Value;
                into.Add(Goal(index, o.position, o.rotation, o.positionWeight, o.rotationWeight));
                n++;
            }
            return n;
        }

        AgesIkGoal Goal(int index, Vector3 position, Quaternion rotation, float positionWeight, float rotationWeight) => new AgesIkGoal
        {
            goal = (uint)index,
            enabled = 1u,
            position_space = AgesRetargetH.AGES_IK_SPACE_WORLD,
            rotation_space = AgesRetargetH.AGES_IK_SPACE_WORLD,
            position_alpha = Mathf.Clamp01(positionWeight * weight),
            rotation_alpha = Mathf.Clamp01(rotationWeight * weight),
            position = AgesPose.Vec((Vector3)position),
            rotation = AgesPose.Quat(rotation),
        };
    }
}

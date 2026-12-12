// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Retarget
{
    /// <summary>
    /// Drives this character from another one's pose through a retargeter. The
    /// source is any AGES character in the same world (AGES Animator, Mecanim
    /// Pose); this object's transforms are the target rig's skeleton.
    /// </summary>
    [AddComponentMenu("AGES/Retargeting and IK/Retarget")]
    [Icon("Packages/com.twest.ages.retarget/Editor/Icons/AgesRetargetRuntime.png")]
    public sealed unsafe class AgesRetargetRuntime : AgesCharacter
    {
        public AgesRetargeter retargeter;
        [Tooltip("The character whose pose is copied.")]
        public AgesCharacter source;
        [Min(0), Tooltip("Ops with a LOD threshold at or below this are skipped.")]
        public int lod;

        public AgesRetargetInstance Instance { get; private set; }
        string[] _opNames;

        protected override void OnEnable()
        {
            if (skeleton == null && retargeter != null && retargeter.targetRig != null) skeleton = retargeter.targetRig.skeleton;
            base.OnEnable();
        }

        protected override void OnJoined()
        {
            if (retargeter == null) throw new System.InvalidOperationException($"{name}: no retargeter assigned");
            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, retargeter);
            var target = retargeter.targetRig.skeleton;
            if (target.BoneCount != skeleton.BoneCount)
                throw new System.InvalidOperationException($"{name}: {skeleton.name} is not the target skeleton of {retargeter.name}");
            _opNames = retargeter.OpNames();
            CreateInstance();
            World.Stage<AgesRetargetStage>().Add(this);
        }

        protected override void OnLeaving()
        {
            World.Stage<AgesRetargetStage>().Remove(this);
            DestroyInstance();
        }

        void CreateInstance()
        {
            var library = AgesRetargetLibrary.Handle;
            var desc = new AgesRetargetInstanceDesc
            {
                size = (uint)sizeof(AgesRetargetInstanceDesc),
                version = AgesRetargetH.AGES_RETARGET_INSTANCE_DESC_VERSION,
                retargeter = retargeter.Id,
                lod = (uint)Mathf.Max(0, lod),
            };
            AgesRetargetInstance instance;
            library.Complete();
            AgesCore.Check(library.Api.retarget_create(library.Context, &desc, &instance), "retarget_create");
            Instance = instance;
        }

        void DestroyInstance()
        {
            if (Instance.id == 0) return;
            var library = AgesRetargetLibrary.Handle;
            library.Complete();
            library.Api.retarget_destroy(library.Context, Instance);
            Instance = default;
        }

        /// <summary>Forgets plant points and filter state (after a teleport or a cut).</summary>
        public void ResetHistory()
        {
            if (Instance.id == 0) return;
            DestroyInstance();
            CreateInstance();
            World.Stage<AgesRetargetStage>().Refresh(this);
        }

        public bool SetOpEnabled(string op, bool on) => SetParam(op, AgesRetargetH.AGES_RETARGET_PARAM_OP_ENABLED, on ? 1f : 0f);
        public bool SetOpAlpha(string op, float alpha) => SetParam(op, AgesRetargetH.AGES_RETARGET_PARAM_OP_ALPHA, alpha);
        public bool SetSourceScale(string op, float scale) => SetParam(op, AgesRetargetH.AGES_RETARGET_PARAM_SOURCE_SCALE, scale);

        bool SetParam(string op, int param, float value)
        {
            int index = _opNames != null ? System.Array.IndexOf(_opNames, op) : -1;
            if (index < 0 || Instance.id == 0) return false;
            var library = AgesRetargetLibrary.Handle;
            library.Complete();
            return library.Api.retarget_set_param(library.Context, Instance, (uint)index, param, value) >= 0;
        }
    }
}

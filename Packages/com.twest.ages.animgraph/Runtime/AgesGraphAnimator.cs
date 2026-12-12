// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Anim;
using UnityEngine;

namespace Ages.AnimGraph
{
    /// <summary>
    /// Runs one graph on one character, on the main thread, in LateUpdate. A
    /// batched job version is not written yet.
    /// </summary>
    [AddComponentMenu("AGES/Animation Graph/AGES Graph Animator")]
    [ExecuteAlways]
    [UnityEngine.Icon("Packages/com.twest.ages.animgraph/Editor/Icons/AgesAnimgraphComponent.png")]
    public sealed unsafe class AgesGraphAnimator : MonoBehaviour
    {
        const int MaxEvents = 32;

        [Tooltip("Animation graph this component evaluates each frame.")]
        public AgesAnimGraph graph;
        [Tooltip("Hierarchy root the skeleton's bone paths start at. Defaults to this object.")]
        public Transform skeletonRoot;
        [Tooltip("Move the object with the root motion the graph produces.")]
        public bool applyRootMotion = true;
        [Tooltip("Do not evaluate in LateUpdate; the caller calls Evaluate(dt) (offline renders, tests).")]
        public bool manualUpdate;

        /// <summary>Clip, montage and state events of the last frame.</summary>
        public event Action<AgesAnimEvent> AnimationEvent;

        AgesAnimgraphInstance _instance;
        Transform[] _bones;
        AgesTransform[] _pose;
        readonly AgesAnimEvent[] _events = new AgesAnimEvent[MaxEvents];
        bool _created;

        void OnEnable()
        {
            if (graph == null || graph.skeleton == null) return;
            var handle = AgesAnimGraphLibrary.Handle;
            AgesAssets.Register(handle, graph);
            _bones = graph.skeleton.Bind(skeletonRoot != null ? skeletonRoot : transform);
            _pose = new AgesTransform[_bones.Length];
            var desc = new AgesAnimgraphInstanceDesc
            {
                size = (uint)sizeof(AgesAnimgraphInstanceDesc),
                version = AgesAnimgraphH.AGES_ANIMGRAPH_INSTANCE_DESC_VERSION,
                graph = graph.Id,
            };
            AgesAnimgraphInstance instance;
            int result = handle.Api.instance_create(handle.Context, &desc, &instance);
            AgesHost.DrainLog();
            AgesCore.Check(result, "instance_create");
            _instance = instance;
            _created = true;
        }

        void OnDisable()
        {
            if (!_created) return;
            var handle = AgesAnimGraphLibrary.Handle;
            handle.Api.instance_destroy(handle.Context, _instance);
            _created = false;
        }

        public void SetFloat(string parameter, float value)
        {
            if (!_created) return;
            var handle = AgesAnimGraphLibrary.Handle;
            var command = new AgesAnimgraphParamCmd { instance = _instance, name_id = AgesCore.NameId(parameter), value = value };
            uint failed;
            handle.Api.set_params(handle.Context, &command, 1, &failed);
        }

        public void SetInteger(string parameter, int value) => SetFloat(parameter, value);
        public void SetBool(string parameter, bool value) => SetFloat(parameter, value ? 1f : 0f);
        public void SetTrigger(string parameter) => SetFloat(parameter, 1f);

        public bool Play(AgesMontage montage, float rate = 1f, string section = null)
        {
            if (montage == null) return false;
            AgesAssets.Register(AgesAnimGraphLibrary.Handle, montage);
            return Send(montage.Id, AgesAnimgraphH.AGES_MONTAGE_CMD_PLAY, rate, -1f, section);
        }

        public bool Stop(AgesMontage montage = null, float blendTime = -1f) =>
            Send(montage != null ? montage.Id : 0, AgesAnimgraphH.AGES_MONTAGE_CMD_STOP, 0f, blendTime, null);

        public bool JumpToSection(AgesMontage montage, string section) =>
            montage != null && Send(montage.Id, AgesAnimgraphH.AGES_MONTAGE_CMD_JUMP_TO_SECTION, 0f, -1f, section);

        bool Send(ulong montage, int command, float rate, float blendTime, string section)
        {
            if (!_created) return false;
            var handle = AgesAnimGraphLibrary.Handle;
            var cmd = new AgesAnimgraphMontageCmd
            {
                instance = _instance,
                montage = montage,
                command = command,
                section = string.IsNullOrEmpty(section) ? 0 : AgesCore.NameId(section),
                rate = rate,
                blend_time = blendTime,
            };
            uint failed;
            return handle.Api.montage_commands(handle.Context, &cmd, 1, &failed) >= 0 && failed == 0;
        }

        void LateUpdate()
        {
            if (!manualUpdate) Evaluate(Time.deltaTime);
        }

        /// <summary>Advances the graph by dt seconds and writes the pose to the bones.</summary>
        public void Evaluate(float dt)
        {
            if (!_created) return;
            var handle = AgesAnimGraphLibrary.Handle;
            AgesAnimgraphInstance instance = _instance;
            uint poseOffset = 0, eventCount = 0;
            AgesTransform rootMotion;
            fixed (AgesTransform* pose = _pose)
            fixed (AgesAnimEvent* events = _events)
            {
                var frame = new AgesAnimgraphFrame
                {
                    size = (uint)sizeof(AgesAnimgraphFrame),
                    version = AgesAnimgraphH.AGES_ANIMGRAPH_FRAME_VERSION,
                    dt = dt,
                    instances = &instance,
                    instance_count = 1,
                    poses = pose,
                    pose_offsets = &poseOffset,
                    root_motion = &rootMotion,
                    events = events,
                    event_counts = &eventCount,
                    max_events_per_instance = MaxEvents,
                };
                handle.Api.evaluate_range(handle.Context, &frame, 0, 1, 0);
            }

            // Bone 0 is the character root: root motion moves it, the pose does not.
            for (int i = 1; i < _bones.Length; i++)
            {
                var bone = _bones[i];
                if (bone == null) continue;
                bone.SetLocalPositionAndRotation((Vector3)AgesPose.Position(_pose[i]), AgesPose.Rotation(_pose[i]));
                bone.localScale = (Vector3)AgesPose.Scale(_pose[i]);
            }
            if (applyRootMotion && dt > 0f)
            {
                var root = skeletonRoot != null ? skeletonRoot : transform;
                root.position += root.TransformVector((Vector3)AgesPose.Position(rootMotion));
                root.rotation *= (Quaternion)AgesPose.Rotation(rootMotion);
            }
            for (int i = 0; i < Math.Min((int)eventCount, MaxEvents); i++) AnimationEvent?.Invoke(_events[i]);
        }
    }
}

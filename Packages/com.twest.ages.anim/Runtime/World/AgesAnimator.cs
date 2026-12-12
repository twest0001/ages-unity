// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Anim
{
    [Flags]
    public enum AgesPlayFlags
    {
        None = 0,
        Loop = (int)AgesAnimH.AGES_ANIM_PLAY_LOOP,
        Once = (int)AgesAnimH.AGES_ANIM_PLAY_ONCE,
        AddSlot = (int)AgesAnimH.AGES_ANIM_PLAY_ADD_SLOT,
        NormalizedStart = (int)AgesAnimH.AGES_ANIM_PLAY_NORMALIZED,
        NoRootMotion = (int)AgesAnimH.AGES_ANIM_PLAY_NO_ROOT_MOTION,
    }

    public enum AgesBlendKind
    {
        Linear = AgesAnimH.AGES_ANIM_BLEND_LINEAR,
        Smooth = AgesAnimH.AGES_ANIM_BLEND_SMOOTH,
        Cut = AgesAnimH.AGES_ANIM_BLEND_CUT,
    }

    /// <summary>Where a character's root motion goes.</summary>
    public enum AgesRootMotionTarget { None, Transform, CharacterController, Rigidbody }

    /// <summary>
    /// Mode B: a native layered clip player. Game code decides what plays; the
    /// pose, root motion and events come back every frame.
    /// </summary>
    [AddComponentMenu("AGES/Animation Core/Animator (native player)")]
    [Icon("Packages/com.twest.ages.anim/Editor/Icons/AgesAnimator.png")]
    public sealed unsafe class AgesAnimator : AgesCharacter, IAgesClipPlayback
    {
        [Tooltip("Played on layer 0 when the component is enabled.")]
        public AgesClip startClip;
        [Tooltip("Other clips to register up front, so Play never stalls.")]
        public List<AgesClip> preload = new List<AgesClip>();
        [Range(1, 8)] public int layers = 1;
        [Tooltip("Curves to read back, matched to clip curves by name.")]
        public List<string> curveNames = new List<string>();
        public AgesRootMotionTarget rootMotion = AgesRootMotionTarget.Transform;

        readonly List<AgesAnimPlayCmd> _plays = new List<AgesAnimPlayCmd>();
        readonly List<AgesAnimParamCmd> _params = new List<AgesAnimParamCmd>();
        float[] _curveValues = Array.Empty<float>();
        CharacterController _controller;
        Rigidbody _body;

        public AgesAnimPlayer Player { get; private set; }
        internal int StageIndex = -1;
        public int CurveCount => _curveValues.Length;
        /// <summary>Last frame's root motion, in the root's space at the start of the frame.</summary>
        public Vector3 DeltaPosition { get; private set; }
        public Quaternion DeltaRotation { get; private set; } = Quaternion.identity;
        /// <summary>Clip events that fired during the last frame.</summary>
        public event Action<AgesAnimEvent> Event;

        protected override void OnJoined()
        {
            var library = AgesAnimLibrary.Handle;
            if (startClip != null) Use(startClip);
            foreach (var clip in preload)
                if (clip != null) Use(clip);

            var ids = new uint[curveNames.Count];
            for (int i = 0; i < ids.Length; i++) ids[i] = AgesCore.NameId(curveNames[i]);
            _curveValues = new float[ids.Length];
            library.Complete();
            fixed (uint* p = ids)
            {
                var desc = new AgesAnimPlayerDesc
                {
                    size = (uint)sizeof(AgesAnimPlayerDesc),
                    version = AgesAnimH.AGES_ANIM_PLAYER_DESC_VERSION,
                    skeleton = skeleton.Id,
                    layer_count = (uint)layers,
                    user_data = (ulong)GetEntityId().GetHashCode(),
                    curve_name_ids = ids.Length > 0 ? p : null,
                    curve_count = (uint)ids.Length,
                };
                AgesAnimPlayer player;
                AgesCore.Check(library.Api.player_create(library.Context, &desc, &player), "player_create");
                Player = player;
            }
            _controller = GetComponent<CharacterController>();
            _body = GetComponent<Rigidbody>();
            World.Stage<AgesPlayersStage>().Add(this);
            if (startClip != null) Play(startClip, blendTime: 0);
        }

        protected override void OnLeaving()
        {
            World.Stage<AgesPlayersStage>().Remove(this);
            if (Player.id != 0)
            {
                var library = AgesAnimLibrary.Handle;
                library.Complete();
                library.Api.player_destroy(library.Context, Player);
                Player = default;
            }
            _plays.Clear();
            _params.Clear();
        }

        readonly Dictionary<ulong, AgesClip> _clips = new Dictionary<ulong, AgesClip>();

        void Use(AgesClip clip)
        {
            AgesAssets.Register(AgesAnimLibrary.Handle, clip);
            _clips[clip.Id] = clip;
        }

        /// <summary>The heaviest clip of layer 0, as of the last frame.</summary>
        public bool TryGetDominantClip(out AgesClip clip, out float time, out float weight, out float rate)
        {
            clip = null;
            time = weight = rate = 0f;
            var slots = new AgesAnimSlotState[4];
            int n = GetSlots(0, slots);
            for (int i = 0; i < n; i++)
                if (slots[i].weight > weight && _clips.TryGetValue(slots[i].clip, out var found))
                {
                    clip = found;
                    time = slots[i].time;
                    weight = slots[i].weight;
                    rate = slots[i].rate;
                }
            return clip != null;
        }

        /// <summary>
        /// Plays a clip on a layer: crossfades over blendTime, or joins the layer's
        /// blend with AddSlot. Takes effect at the next animation frame.
        /// </summary>
        public void Play(AgesClip clip, int layer = 0, float blendTime = 0.25f, float rate = 1f, float startTime = 0f,
            float weight = 1f, AgesPlayFlags flags = AgesPlayFlags.None, AgesBlendKind blend = AgesBlendKind.Smooth,
            string syncGroup = null)
        {
            if (clip == null || !IsRegistered) return;
            Use(clip);
            _plays.Add(new AgesAnimPlayCmd
            {
                player = Player, clip = clip.Id, layer = (uint)layer, flags = (uint)flags, start_time = startTime,
                rate = rate, weight = weight, blend_time = blendTime, blend_kind = (int)blend,
                sync_group = string.IsNullOrEmpty(syncGroup) ? 0u : AgesCore.NameId(syncGroup),
            });
        }

        void Param(int param, int layer, int slot, float value, float blendTime)
        {
            if (!IsRegistered) return;
            _params.Add(new AgesAnimParamCmd
            {
                player = Player, param = param, layer = (uint)layer, slot = (uint)slot, value = value, blend_time = blendTime,
            });
        }

        public void SetRate(float rate, int layer = 0) => Param(AgesAnimH.AGES_ANIM_PARAM_RATE, layer, 0, rate, 0);
        public void SetTime(float seconds, int layer = 0) => Param(AgesAnimH.AGES_ANIM_PARAM_TIME, layer, 0, seconds, 0);
        public void SetSlotWeight(int slot, float weight, float blendTime = 0, int layer = 0) =>
            Param(AgesAnimH.AGES_ANIM_PARAM_SLOT_WEIGHT, layer, slot, weight, blendTime);
        public void SetLayerWeight(int layer, float weight, float blendTime = 0) =>
            Param(AgesAnimH.AGES_ANIM_PARAM_LAYER_WEIGHT, layer, 0, weight, blendTime);
        public void Stop(int layer = 0, float blendTime = 0.25f) => Param(AgesAnimH.AGES_ANIM_PARAM_STOP, layer, 0, 0, blendTime);

        /// <summary>Layer mode, weight and mask. Applied immediately.</summary>
        public void SetLayer(int layer, bool additive, float weight, AgesBoneMask mask = null)
        {
            if (!IsRegistered) return;
            var library = AgesAnimLibrary.Handle;
            if (mask != null) AgesAssets.Register(library, mask);
            library.Complete();
            var desc = new AgesAnimLayerDesc
            {
                size = (uint)sizeof(AgesAnimLayerDesc),
                version = AgesAnimH.AGES_ANIM_LAYER_DESC_VERSION,
                mode = additive ? AgesAnimH.AGES_ANIM_LAYER_ADDITIVE : AgesAnimH.AGES_ANIM_LAYER_OVERRIDE,
                weight = weight,
                mask = mask != null ? mask.Id : 0,
            };
            AgesCore.Check(library.Api.player_set_layer(library.Context, Player, (uint)layer, &desc), "player_set_layer");
        }

        /// <summary>The layer's clips, times and weights, as of the last frame.</summary>
        public int GetSlots(int layer, AgesAnimSlotState[] into)
        {
            if (!IsRegistered || into == null || into.Length == 0) return 0;
            var library = AgesAnimLibrary.Handle;
            uint count = 0;
            fixed (AgesAnimSlotState* p = into)
                library.Api.player_get_slots(library.Context, Player, (uint)layer, p, (uint)into.Length, &count);
            return (int)Math.Min(count, (uint)into.Length);
        }

        public float GetCurve(string curveName)
        {
            int i = curveNames.IndexOf(curveName);
            return i >= 0 && i < _curveValues.Length ? _curveValues[i] : 0f;
        }

        internal void TakeCommands(NativeList<AgesAnimPlayCmd> plays, NativeList<AgesAnimParamCmd> parameters)
        {
            foreach (var p in _plays) plays.Add(p);
            foreach (var p in _params) parameters.Add(p);
            _plays.Clear();
            _params.Clear();
        }

        internal void ReadResults(in AgesTransform motion, NativeArray<float> curves, int curveOffset,
            NativeArray<AgesAnimEvent> events, int eventOffset, int eventCount, bool overflow)
        {
            DeltaPosition = AgesPose.Position(motion);
            var q = new Quaternion(motion.rot.x, motion.rot.y, motion.rot.z, motion.rot.w);
            DeltaRotation = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w > 0.5f ? q : Quaternion.identity;
            for (int i = 0; i < _curveValues.Length; i++) _curveValues[i] = curves[curveOffset + i];
            if (RootMotionModifiers.Count > 0)
            {
                var position = DeltaPosition;
                var rotation = DeltaRotation;
                ModifyRootMotion(World.LastDeltaTime, ref position, ref rotation);
                DeltaPosition = position;
                DeltaRotation = rotation;
            }
            ApplyRootMotion();
            if (overflow) Debug.LogWarning($"[ages] {name}: more clip events than fit in one frame; some were dropped", this);
            var handler = Event;
            if (handler == null) return;
            for (int i = 0; i < eventCount; i++) handler(events[eventOffset + i]);
        }

        void ApplyRootMotion()
        {
            var t = Root;
            if (rootMotion == AgesRootMotionTarget.None) return;
            Vector3 world = t.TransformVector(DeltaPosition);
            Quaternion rotation = t.rotation * DeltaRotation;
            switch (rootMotion)
            {
                case AgesRootMotionTarget.CharacterController when _controller != null && _controller.enabled:
                    _controller.Move(world);
                    t.rotation = rotation;
                    break;
                case AgesRootMotionTarget.Rigidbody when _body != null:
                    _body.MovePosition(_body.position + world);
                    _body.MoveRotation(rotation);
                    break;
                default:
                    t.SetPositionAndRotation(t.position + world, rotation);
                    break;
            }
        }
    }
}

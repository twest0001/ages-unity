// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.IK
{
    /// <summary>
    /// An <see cref="AgesIkProfile"/> resolved against one character: the bones found, the compact skeleton the
    /// library works on, and the library's character. Bones the rig does not use are not in it: Unity moves them with
    /// their parents.
    /// </summary>
    public sealed unsafe class AgesIkRig : IDisposable
    {
        public Transform Root { get; private set; }
        public Animator Animator { get; private set; }
        public AgesIkProfile Profile { get; private set; }
        public Transform[] Bones { get; private set; }
        public int[] Parents { get; private set; }
        /// <summary>The reference pose in character space (meters, relative to the root).</summary>
        public AgesTransform[] RefPose { get; private set; }
        public AgesIkxCharacter Handle { get; private set; }
        public int LimbCount, HandCount, FootCount, AimCount;
        public int PelvisBone = -1;
        readonly Dictionary<Transform, int> _index = new Dictionary<Transform, int>();
        int _epoch;
        static readonly List<ulong> s_Alive = new List<ulong>();

        /// <summary>Bone index of the end bone of limb <paramref name="limb"/>.</summary>
        public int LimbEnd(int limb) => _limbEnds[limb];
        int[] _limbEnds = new int[0];

        public int BoneIndex(Transform t) => t != null && _index.TryGetValue(t, out int i) ? i : -1;
        public bool IsAlive => Handle.id != 0 && IkSystem.Handle.IsCurrent(_epoch);

        public static AgesIkRig Build(Transform root, Animator animator, AgesIkProfile profile, out string error)
        {
            error = null;
            var rig = new AgesIkRig { Root = root, Animator = animator, Profile = profile };
            return rig.Resolve(out error) ? rig : null;
        }

        bool Resolve(out string errorOut)
        {
            _error = null;
            bool ok = ResolveCore();
            errorOut = _error;
            return ok;
        }

        string _error;
        bool ResolveCore()
        {
            var p = Profile;
            if (p == null || Root == null) { _error = "no IK rig or character root"; return false; }
            if (p.chains.Count > AgesIkH.AGES_IKX_MAX_LIMBS || p.hands.Count > AgesIkH.AGES_IKX_MAX_HANDS ||
                p.feet.Count > AgesIkH.AGES_IKX_MAX_FEET || p.aims.Count > AgesIkH.AGES_IKX_MAX_AIMS ||
                p.fullBody.Count > AgesIkH.AGES_IKX_MAX_FBIK_BONES)
            { _error = "the IK rig has more chains, hands, feet, aims or full-body bones than the library allows"; return false; }

            var selected = new HashSet<Transform>();
            Transform Need(IkBone b, string what)
            {
                var t = b.Resolve(Root, Animator);
                if (t == null) { _error ??= $"bone not found: {what} ({b})"; return null; }
                if (!t.IsChildOf(Root) || t == Root) { _error ??= $"bone '{t.name}' ({what}) is not below the character root"; return null; }
                selected.Add(t);
                return t;
            }
            var chains = new Transform[p.chains.Count][];
            for (int i = 0; i < chains.Length; i++)
            {
                var c = p.chains[i];
                chains[i] = new[] { Need(c.root, c.name + " root"), Need(c.mid, c.name + " middle"), Need(c.end, c.name + " end") };
                if (_error != null) return false;
                if (!chains[i][1].IsChildOf(chains[i][0]) || !chains[i][2].IsChildOf(chains[i][1]))
                { _error = $"chain {c.name}: each bone must be below the one before it"; return false; }
            }
            var fingers = new Transform[p.hands.Count][];
            for (int h = 0; h < fingers.Length; h++)
            {
                if (p.FindChain(p.hands[h].arm) < 0) { _error = $"hand {p.hands[h].name}: no chain called '{p.hands[h].arm}'"; return false; }
                fingers[h] = new Transform[15];
                for (int f = 0; f < 15; f++)
                    if (p.hands[h].fingers[f].IsSet) fingers[h][f] = Need(p.hands[h].fingers[f], p.hands[h].name + " finger " + f);
                if (_error != null) return false;
            }
            var toes = new Transform[p.feet.Count];
            for (int f = 0; f < toes.Length; f++)
            {
                if (p.FindChain(p.feet[f].leg) < 0) { _error = $"foot {p.feet[f].name}: no chain called '{p.feet[f].leg}'"; return false; }
                if (p.feet[f].toe.IsSet) toes[f] = Need(p.feet[f].toe, p.feet[f].name + " toe");
            }
            var aimBones = new Transform[p.aims.Count][];
            for (int a = 0; a < aimBones.Length; a++)
            {
                aimBones[a] = new Transform[p.aims[a].bones.Count];
                for (int k = 0; k < aimBones[a].Length; k++) aimBones[a][k] = Need(p.aims[a].bones[k], p.aims[a].name);
            }
            Transform pelvis = p.pelvis.IsSet ? Need(p.pelvis, "pelvis") : null;
            var full = new List<Transform>();
            // Full-body bones are optional: a Mecanim humanoid may lack UpperChest or Neck.
            foreach (var b in p.fullBody) { if (b.Resolve(Root, Animator) == null) continue; var t = Need(b, "full body"); if (t != null) full.Add(t); }
            if (_error != null) return false;

            // The compact skeleton: selected bones in hierarchy order, each below its nearest selected ancestor.
            var order = new List<Transform>();
            void Visit(Transform t)
            {
                if (selected.Contains(t)) order.Add(t);
                for (int i = 0; i < t.childCount; i++) Visit(t.GetChild(i));
            }
            Visit(Root);
            if (order.Count < 2 || order.Count > AgesIkH.AGES_IKX_MAX_BONES)
            { _error = $"the IK rig uses {order.Count} bones, the library takes 2 to {AgesIkH.AGES_IKX_MAX_BONES}"; return false; }
            Bones = order.ToArray();
            for (int i = 0; i < Bones.Length; i++) _index[Bones[i]] = i;
            Parents = new int[Bones.Length];
            for (int i = 0; i < Bones.Length; i++)
            {
                Parents[i] = -1;
                for (var t = Bones[i].parent; t != null && t != Root.parent; t = t.parent)
                    if (_index.TryGetValue(t, out int parent)) { Parents[i] = parent; break; }
            }
            RefPose = CaptureReference();

            var desc = new AgesIkxCharacterDesc
            {
                size = (uint)sizeof(AgesIkxCharacterDesc),
                version = AgesIkH.AGES_IKX_CHARACTER_DESC_VERSION,
                bone_count = (uint)Bones.Length,
                limb_count = (uint)chains.Length, hand_count = (uint)fingers.Length,
                foot_count = (uint)toes.Length, aim_count = (uint)aimBones.Length,
                pelvis_bone = pelvis != null ? BoneIndex(pelvis) : -1,
            };
            PelvisBone = (int)desc.pelvis_bone;
            LimbCount = chains.Length; HandCount = fingers.Length; FootCount = toes.Length; AimCount = aimBones.Length;
            _limbEnds = new int[chains.Length];
            for (int i = 0; i < chains.Length; i++)
            {
                ref var l = ref desc.Limb(i);
                _limbEnds[i] = BoneIndex(chains[i][2]);
                l.root = BoneIndex(chains[i][0]); l.mid = BoneIndex(chains[i][1]); l.end = BoneIndex(chains[i][2]);
                l.flags = p.chains[i].leg ? AgesIkH.AGES_IKX_LIMB_LEG : 0;
                l.bend_hint = IkConvert.V(p.chains[i].bendHint);
            }
            for (int h = 0; h < fingers.Length; h++)
            {
                ref var d = ref desc.Hand(h);
                d.limb = p.FindChain(p.hands[h].arm);
                for (int f = 0; f < 15; f++) d.fingers[f] = fingers[h][f] != null ? BoneIndex(fingers[h][f]) : -1;
                d.palm_normal = IkConvert.V(p.hands[h].palmNormal.sqrMagnitude > 1e-6f ? p.hands[h].palmNormal.normalized : Vector3.down);
            }
            for (int f = 0; f < toes.Length; f++)
            {
                ref var d = ref desc.Foot(f);
                d.limb = p.FindChain(p.feet[f].leg);
                d.toe_bone = toes[f] != null ? BoneIndex(toes[f]) : -1;
                d.ankle_height = Mathf.Max(0f, p.feet[f].ankleHeight);
            }
            for (int a = 0; a < aimBones.Length; a++)
            {
                ref var d = ref desc.Aim(a);
                for (int k = 0; k < 4; k++) { d.bones[k] = -1; d.weights[k] = 0f; }
                var list = aimBones[a];
                if (list.Length == 0 || list.Length > 4) { _error = $"aim {p.aims[a].name} needs 1 to 4 bones"; return false; }
                for (int k = 0; k < list.Length; k++)
                {
                    d.bones[k] = BoneIndex(list[k]);
                    d.weights[k] = k < p.aims[a].weights.Count ? Mathf.Max(0f, p.aims[a].weights[k]) : 1f;
                }
                // The axis that looks is the character's forward in the tip bone's own space.
                var tipRot = IkConvert.Q(RefPose[BoneIndex(list[list.Length - 1])].rot);
                d.axis = IkConvert.V(Quaternion.Inverse(tipRot) * Vector3.forward);
                d.max_angle = p.aims[a].maxAngle * Mathf.Deg2Rad;
            }
            var set = new SortedSet<int>();
            foreach (var t in full) set.Add(BoneIndex(t));
            desc.fbik_bone_count = (uint)set.Count;
            int n = 0;
            foreach (int b in set) desc.fbik_bones[n++] = b;

            fixed (int* parents = Parents)
            fixed (AgesTransform* refPose = RefPose)
            {
                desc.parents = parents;
                desc.ref_pose = refPose;
                var handle = IkSystem.Open();
                AgesIkxCharacter h;
                int r = handle.Api.character_create(handle.Context, &desc, &h);
                if (r != AgesAbiH.AGES_OK) { _error = $"ages_ik rejected the character ({r}): check the bones, chains and hands of '{p.name}'"; return false; }
                Handle = h;
                _epoch = handle.Epoch;
                lock (s_Alive) s_Alive.Add(h.id);
            }
            return true;
        }

        // The reference pose: the skeleton as it stands now, or the Mecanim muscle-zero pose when the rig asks for it.
        AgesTransform[] CaptureReference()
        {
            var saved = new List<(Transform t, Vector3 p, Quaternion r, Vector3 s)>();
            bool human = Profile.useMuscleZeroPose && Animator != null && Animator.isHuman && Animator.avatar != null;
            HumanPoseHandler handler = null;
            if (human)
            {
                foreach (var t in Root.GetComponentsInChildren<Transform>(true)) saved.Add((t, t.localPosition, t.localRotation, t.localScale));
                var oldRootPos = Root.position; var oldRootRot = Root.rotation;
                handler = new HumanPoseHandler(Animator.avatar, Root);
                var pose = new HumanPose();
                handler.GetHumanPose(ref pose);
                for (int i = 0; i < pose.muscles.Length; i++) pose.muscles[i] = 0f;
                handler.SetHumanPose(ref pose);
                Root.SetPositionAndRotation(oldRootPos, oldRootRot);
            }
            var result = new AgesTransform[Bones.Length];
            var inv = Quaternion.Inverse(Root.rotation);
            for (int i = 0; i < Bones.Length; i++)
                result[i] = IkConvert.T(inv * (Bones[i].position - Root.position), inv * Bones[i].rotation);
            if (human)
            {
                foreach (var (t, p, r, s) in saved) { t.localPosition = p; t.localRotation = r; t.localScale = s; }
                handler.Dispose();
            }
            return result;
        }

        public bool SetParams(in AgesIkxParams p)
        {
            if (!IsAlive) return false;
            var handle = IkSystem.Handle;
            fixed (AgesIkxParams* ptr = &p) return handle.Api.character_set_params(handle.Context, Handle, ptr) == AgesAbiH.AGES_OK;
        }

        public void ResetHistory()
        {
            if (!IsAlive) return;
            var handle = IkSystem.Handle;
            handle.Api.character_reset(handle.Context, Handle);
        }

        public bool LimbLengths(int limb, out float upper, out float lower)
        {
            upper = lower = 0f;
            if (!IsAlive) return false;
            var handle = IkSystem.Handle;
            float u, l;
            if (handle.Api.limb_lengths(handle.Context, Handle, (uint)limb, &u, &l) != AgesAbiH.AGES_OK) return false;
            upper = u; lower = l;
            return true;
        }

        public void Dispose()
        {
            if (Handle.id == 0) return;
            var handle = IkSystem.Handle;
            if (handle.IsCurrent(_epoch)) handle.Api.character_destroy(handle.Context, Handle);
            lock (s_Alive) s_Alive.Remove(Handle.id);
            Handle = default;
        }

        /// <summary>Removes the library's characters that no managed object owns any more (after a script reload).</summary>
        internal static void DestroyLeaked()
        {
            var handle = IkSystem.Handle;
            if (!handle.IsAttached) return;
            lock (s_Alive)
            {
                foreach (ulong id in s_Alive) handle.Api.character_destroy(handle.Context, new AgesIkxCharacter { id = id });
                s_Alive.Clear();
            }
        }
    }
}

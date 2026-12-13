// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.IK
{
    /// <summary>A hand held on a grip point.</summary>
    [Serializable]
    public sealed class IkGripBinding
    {
        [Tooltip("Name of the hand in the IK rig (LeftHand or RightHand for the humanoid).")] public string hand = "RightHand";
        public AgesGripPoint point;
        [Range(0, 1)] public float weight = 1f;
        [Range(0, 1), Tooltip("How far the fingers curl around the grip.")] public float curl = 1f;
        [Tooltip("Let the arm stretch a little to reach.")] public bool allowStretch = true;
        [Tooltip("Optional: the elbow bends toward this.")] public Transform elbowHint;
        [Tooltip("Optional: the caller owns the hand's roll. The hand takes this transform's rotation (world) and the arm reaches the grip for it. With curl 0 the caller owns the fingers too.")] public Transform handRoll;
        [Tooltip("Wrap the fingers the other way round the grip (the thumb side of the palm is swapped).")] public bool flipWrap;
        internal float blend;
    }

    /// <summary>A limb that reaches for a target.</summary>
    [Serializable]
    public sealed class IkLimbBinding
    {
        [Tooltip("Name of the chain in the IK rig (LeftArm, RightLeg ...).")] public string chain = "RightArm";
        public Transform target;
        public bool matchRotation;
        [Tooltip("Optional: the middle joint (elbow, knee) bends toward this.")] public Transform pole;
        [Range(0, 1)] public float weight = 1f;
        public bool allowStretch;
        [Min(1), Tooltip("Longest the limb may stretch, as a multiple of its length.")] public float maxStretch = 1.15f;
        [Range(0.5f, 1f), Tooltip("Soft IK: 1 = off, 0.9 = ease the last 10 percent of the reach.")] public float soft = 1f;
    }

    /// <summary>A bone the full-body solver pulls to a target.</summary>
    [Serializable]
    public sealed class IkEffectorBinding
    {
        public IkBone bone = IkBone.Of(HumanBodyBones.RightHand);
        public Transform target;
        [Range(0, 1)] public float weight = 1f;
        [Range(0, 1)] public float rotationWeight;
    }

    /// <summary>Foot placement on uneven ground.</summary>
    [Serializable]
    public sealed class IkFootSettings
    {
        public bool enabled = true;
        public LayerMask ground = ~0;
        [Min(0.05f), Tooltip("How far above the ankle the ground probe starts, meters.")] public float probeUp = 0.5f;
        [Min(0.05f), Tooltip("How far below the character root the probe reaches, meters.")] public float probeDown = 0.8f;
        [Range(0, 1)] public float weight = 1f;
    }

    /// <summary>Solver tuning in centimeters, seconds and degrees.</summary>
    [Serializable]
    public sealed class IkTuning
    {
        [Min(0), Tooltip("Sole height under which a foot counts as planted.")] public float plantHeightCm = 3f;
        [Min(1), Tooltip("Sole height above which a foot ignores the ground.")] public float liftHeightCm = 15f;
        [Min(0)] public float maxPelvisDropCm = 45f;
        [Min(0)] public float maxPelvisRaiseCm = 25f;
        [Min(0)] public float pelvisHalfLife = 0.08f;
        [Min(0)] public float footHalfLife = 0.05f;
        [Range(0, 90)] public float maxFootTilt = 40f;
        [Min(0), Tooltip("Finger curl smoothing. 0 = snap.")] public float curlHalfLife;
        [Range(1, 64), Tooltip("Full-body solver iterations.")] public int fullBodyIterations = 24;
        [Range(0, 1), Tooltip("How strongly the full-body solver pulls bones back to the animated pose.")] public float poseStiffness = 0.12f;
        [Range(0, 1), Tooltip("How firmly the pelvis stays where it was animated.")] public float rootStiffness = 0.15f;
        [Range(0, 32)] public int fullBodyPinIterations = 16;
    }

    /// <summary>What the library reported for one goal in the last frame.</summary>
    public struct IkGoalReport
    {
        public int kind;
        public string name;
        public float error, stretch, aux;
        public bool outOfReach;
    }

    /// <summary>
    /// IK for one character: feet on the ground, hands on grips, limbs on targets, a head that looks, a body that reaches.
    /// Add it next to the Animator. It runs after the animation, in LateUpdate, in one batch with every other
    /// character (see <see cref="AgesIkRunner"/>).
    /// </summary>
    [AddComponentMenu("AGES/IK/IK Character")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(100)]
    [UnityEngine.Icon("Packages/com.twest.ages.ik/Editor/Icons/AgesIkComponent.png")]
    public sealed class AgesIkCharacter : MonoBehaviour
    {
        [Tooltip("The rig. None = the standard humanoid.")] public AgesIkProfile profile;
        [Tooltip("The character root: bones are measured from it. Default: this object.")] public Transform root;
        public Animator animator;
        [Range(0, 1), Tooltip("Master weight of every IK goal of this character.")] public float weight = 1f;
        public IkFootSettings footPlacement = new IkFootSettings();
        public List<IkGripBinding> grips = new List<IkGripBinding>();
        public List<IkLimbBinding> limbs = new List<IkLimbBinding>();
        public List<IkEffectorBinding> effectors = new List<IkEffectorBinding>();
        [Tooltip("The head looks at this.")] public Transform lookTarget;
        [Range(0, 1)] public float lookWeight = 1f;
        [Min(0.01f), Tooltip("Seconds a grip takes to fade in or out.")] public float gripBlendTime = 0.15f;
        public IkTuning tuning = new IkTuning();

        public AgesIkRig Rig { get; private set; }
        public string Error { get; private set; }
        public IReadOnlyList<IkGoalReport> Reports => _reports;
        public Transform Root => root != null ? root : transform;

        readonly List<IkGoalReport> _reports = new List<IkGoalReport>();
        readonly List<(int kind, string name)> _goalNames = new List<(int, string)>();
        AgesIkProfile _runtimeProfile;
        readonly List<float> _blend = new List<float>();
        float _tuningHash;

        void OnEnable()
        {
            Build();
            AgesIkRunner.Add(this);
        }

        void OnDisable()
        {
            AgesIkRunner.Remove(this);
            Rig?.Dispose();
            Rig = null;
            if (_runtimeProfile != null) { Destroy(_runtimeProfile); _runtimeProfile = null; }
        }

        /// <summary>Builds the rig again, e.g. after the profile or the skeleton changed.</summary>
        public bool Build()
        {
            Rig?.Dispose();
            Rig = null;
            Error = null;
            var anim = animator != null ? animator : GetComponentInChildren<Animator>();
            var p = profile;
            if (p == null)
            {
                if (_runtimeProfile == null) _runtimeProfile = AgesIkProfile.CreateHumanoid();
                p = _runtimeProfile;
            }
            Rig = AgesIkRig.Build(Root, anim, p, out string error);
            if (Rig == null)
            {
                Error = error;
                Debug.LogWarning($"AGES IK: {name}: {error}", this);
                return false;
            }
            ApplyTuning();
            AgesIkRunner.MarkDirty();
            return true;
        }

        /// <summary>Sends <see cref="tuning"/> to the library.</summary>
        public void ApplyTuning()
        {
            if (Rig == null || !Rig.IsAlive) return;
            var handle = IkSystem.Open();
            AgesIkxParams p;
            unsafe { handle.Api.params_default(handle.Context, &p); }
            var t = tuning;
            // The library works in meters here: Unity's units.
            p.plant_height = t.plantHeightCm * 0.01f;
            p.lift_height = Mathf.Max(t.liftHeightCm, t.plantHeightCm + 0.5f) * 0.01f;
            p.max_pelvis_drop = t.maxPelvisDropCm * 0.01f;
            p.max_pelvis_raise = t.maxPelvisRaiseCm * 0.01f;
            p.pelvis_halflife = t.pelvisHalfLife;
            p.foot_halflife = t.footHalfLife;
            p.max_foot_tilt = t.maxFootTilt * Mathf.Deg2Rad;
            p.curl_halflife = t.curlHalfLife;
            p.fbik_iterations = t.fullBodyIterations;
            p.fbik_pose_stiffness = t.poseStiffness;
            p.fbik_root_stiffness = t.rootStiffness;
            p.fbik_pin_iterations = t.fullBodyPinIterations;
            Rig.SetParams(p);
        }

        // ---- scripting ---------------------------------------------------------------------------------

        /// <summary>Takes hold of a grip point with a hand. The hand fades in over <see cref="gripBlendTime"/>.</summary>
        public void Grip(string hand, AgesGripPoint point)
        {
            var g = grips.Find(b => b.hand == hand);
            if (g == null) { g = new IkGripBinding { hand = hand }; grips.Add(g); }
            g.point = point;
        }

        /// <summary>Lets go: the hand fades back to the animation.</summary>
        public void Release(string hand)
        {
            var g = grips.Find(b => b.hand == hand);
            if (g != null) g.point = null;
        }

        public IkLimbBinding Reach(string chain, Transform target, bool matchRotation = false)
        {
            var l = limbs.Find(b => b.chain == chain);
            if (l == null) { l = new IkLimbBinding { chain = chain }; limbs.Add(l); }
            l.target = target;
            l.matchRotation = matchRotation;
            return l;
        }

        // ---- goals ---------------------------------------------------------------------------------------

        Vector3 ToModel(Vector3 world) => Quaternion.Inverse(Root.rotation) * (world - Root.position);
        Vector3 ToModelDir(Vector3 world) => Quaternion.Inverse(Root.rotation) * world;

        /// <summary>Appends this frame's goals; returns how many. Called by the runner on the main thread.</summary>
        internal int CollectGoals(NativeList<AgesIkxGoal> goals, float dt)
        {
            _goalNames.Clear();
            var rig = Rig;
            if (rig == null || !rig.IsAlive || weight <= 0f) return 0;
            var profile = rig.Profile;
            int start = goals.Length;
            float master = weight;

            // Feet: probe the ground under each ankle.
            if (footPlacement.enabled)
                for (int f = 0; f < rig.FootCount; f++)
                {
                    var ankle = rig.Bones[rig.LimbEnd(profile.FindChain(profile.feet[f].leg))];
                    var origin = ankle.position + Root.up * footPlacement.probeUp;
                    float reach = footPlacement.probeUp + footPlacement.probeDown + Mathf.Max(0f, Vector3.Dot(ankle.position - Root.position, Root.up));
                    if (!Physics.Raycast(origin, -Root.up, out var hit, reach, footPlacement.ground, QueryTriggerInteraction.Ignore)) continue;
                    var g = NewGoal(AgesIkH.AGES_IKX_GOAL_FOOT, f, master * footPlacement.weight);
                    g.position = IkConvert.V(ToModel(hit.point));
                    g.axis = IkConvert.V(ToModelDir(hit.normal));
                    g.flags = AgesIkH.AGES_IKX_GF_GROUND;
                    goals.Add(g);
                    _goalNames.Add((AgesIkH.AGES_IKX_GOAL_FOOT, profile.feet[f].name));
                }

            // Full-body effectors.
            foreach (var e in effectors)
            {
                if (e.target == null || e.weight <= 0f) continue;
                int bone = rig.BoneIndex(e.bone.Resolve(Root, rig.Animator));
                if (bone < 0) continue;
                var g = NewGoal(AgesIkH.AGES_IKX_GOAL_FBIK, bone, master * e.weight);
                g.position = IkConvert.V(ToModel(e.target.position));
                if (e.rotationWeight > 0f)
                {
                    g.flags |= AgesIkH.AGES_IKX_GF_ROTATION;
                    g.rotation = IkConvert.Q(Quaternion.Inverse(Root.rotation) * e.target.rotation);
                    g.rotation_weight = e.rotationWeight;
                }
                goals.Add(g);
                _goalNames.Add((AgesIkH.AGES_IKX_GOAL_FBIK, e.bone.ToString()));
            }

            // Limbs.
            foreach (var l in limbs)
            {
                int chain = profile.FindChain(l.chain);
                if (l.target == null || chain < 0 || l.weight <= 0f) continue;
                var g = NewGoal(AgesIkH.AGES_IKX_GOAL_LIMB, chain, master * l.weight);
                g.position = IkConvert.V(ToModel(l.target.position));
                if (l.matchRotation)
                {
                    g.flags |= AgesIkH.AGES_IKX_GF_ROTATION;
                    g.rotation = IkConvert.Q(Quaternion.Inverse(Root.rotation) * l.target.rotation);
                    g.rotation_weight = 1f;
                }
                if (l.pole != null) { g.flags |= AgesIkH.AGES_IKX_GF_POLE; g.pole = IkConvert.V(ToModel(l.pole.position)); }
                if (l.allowStretch) { g.flags |= AgesIkH.AGES_IKX_GF_STRETCH; g.max_stretch = l.maxStretch; g.stretch_start = 1f; }
                g.soft_percent = l.soft >= 0.999f ? 0f : l.soft;
                goals.Add(g);
                _goalNames.Add((AgesIkH.AGES_IKX_GOAL_LIMB, l.chain));
            }

            // Grips: each hand fades in and out.
            foreach (var b in grips)
            {
                float target = b.point != null && b.point.isActiveAndEnabled ? b.weight : 0f;
                b.blend = Mathf.MoveTowards(b.blend, target, dt / Mathf.Max(gripBlendTime, 0.01f));
                int hand = profile.FindHand(b.hand);
                var point = b.point;
                if (hand < 0 || point == null || b.blend <= 0f) continue;
                var g = NewGoal(AgesIkH.AGES_IKX_GOAL_GRIP, hand, master * b.blend);
                g.position = IkConvert.V(ToModel(point.Centre));
                g.axis = IkConvert.V(ToModelDir(point.Axis));
                g.contact = IkConvert.V(ToModelDir(point.Contact));
                g.radius = point.radius;
                g.curl = b.curl;
                g.pad_distance = point.padDistance;
                g.thumb_opposition = point.thumbOpposition;
                if (b.hand.StartsWith("Left", StringComparison.OrdinalIgnoreCase)) g.flags |= AgesIkH.AGES_IKX_GF_LEFT;
                if (b.allowStretch) { g.flags |= AgesIkH.AGES_IKX_GF_STRETCH; g.max_stretch = 1.12f; g.stretch_start = 1f; }
                if (b.flipWrap) g.flags |= AgesIkH.AGES_IKX_GF_FLIP_WRAP;
                if (b.handRoll != null)
                {
                    g.flags |= AgesIkH.AGES_IKX_GF_OWN_ROLL;
                    g.rotation = IkConvert.Q(Quaternion.Inverse(Root.rotation) * b.handRoll.rotation);
                }
                if (b.elbowHint != null) { g.flags |= AgesIkH.AGES_IKX_GF_POLE; g.pole = IkConvert.V(ToModel(b.elbowHint.position)); }
                goals.Add(g);
                _goalNames.Add((AgesIkH.AGES_IKX_GOAL_GRIP, b.hand));
            }

            // Look at.
            if (lookTarget != null && lookWeight > 0f && rig.AimCount > 0)
            {
                var g = NewGoal(AgesIkH.AGES_IKX_GOAL_AIM, 0, master * lookWeight);
                g.position = IkConvert.V(ToModel(lookTarget.position));
                goals.Add(g);
                _goalNames.Add((AgesIkH.AGES_IKX_GOAL_AIM, profile.aims[0].name));
            }
            return goals.Length - start;
        }

        static AgesIkxGoal NewGoal(int kind, int index, float weight) => new AgesIkxGoal
        {
            kind = (uint)kind, index = (uint)index, weight = Mathf.Clamp01(weight),
            rotation = new AgesQuat { w = 1f },
        };

        internal unsafe void StoreResults(AgesIkxResult* results, int count)
        {
            _reports.Clear();
            for (int i = 0; i < count && i < _goalNames.Count; i++)
                _reports.Add(new IkGoalReport
                {
                    kind = _goalNames[i].kind, name = _goalNames[i].name,
                    error = results[i].error, stretch = results[i].stretch, aux = results[i].aux,
                    outOfReach = (results[i].flags & 1u) != 0,
                });
        }

        /// <summary>The report of the first goal of this kind and name, or null.</summary>
        public IkGoalReport? Report(int kind, string goalName)
        {
            foreach (var r in _reports) if (r.kind == kind && r.name == goalName) return r;
            return null;
        }
    }
}

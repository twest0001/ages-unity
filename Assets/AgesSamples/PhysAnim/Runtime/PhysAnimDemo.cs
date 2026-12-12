// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A walking character that reacts to hits with its upper body, goes ragdoll,
// blends back to animation and walks on. The same timeline checks itself: a
// hidden twin plays the animation alone, so every difference is physics.
using System.Collections.Generic;
using Ages.PhysAnim;
using UnityEngine;

namespace Ages.Samples.PhysAnim
{
    public sealed class PhysAnimDemo : MonoBehaviour
    {
        public AgesRagdoll ragdoll;
        public Transform twin;
        public AnimationClip idle, walk;
        public Camera view;
        public Material ballMaterial;

        public const float Seconds = 26f;
        const float WalkSpeed = 1.5f, DropAt = 13f, GetUpAt = 17f, GetUpBlend = 1.6f, ReactivateAt = 19.4f;

        sealed class Shot
        {
            public float at, impulse, strength;
            public string bone;
            public Vector3 direction; // in the character's space
            public bool done;
            public Transform ball;
        }

        // Pushes in the character's space: z forward, x its right.
        readonly Shot[] _shots =
        {
            new Shot { at = 4f, bone = "chest", direction = new Vector3(0, 0, -1), impulse = 70, strength = 0.15f },
            new Shot { at = 7.5f, bone = "head", direction = new Vector3(-1, 0, -0.3f), impulse = 22, strength = 0.15f },
            new Shot { at = 10.3f, bone = "r_upperarm", direction = new Vector3(-0.2f, 0.1f, -1), impulse = 30, strength = 0.1f },
            new Shot { at = DropAt, bone = "chest", direction = new Vector3(0, 0.25f, -1), impulse = 170, strength = 0.1f },
            new Shot { at = 23f, bone = "chest", direction = new Vector3(-1, 0, -0.5f), impulse = 60, strength = 0.15f },
        };

        static readonly string[] s_Upper = { "chest", "head", "l_hand", "r_hand" };
        static readonly string[] s_Bodies = { "hips", "spine", "chest", "head", "l_lowerarm", "r_lowerarm", "l_lowerleg", "r_lowerleg" };
        static readonly string[] s_Legs = { "l_foot", "r_foot" };

        Transform[] _bones, _twinBones;
        Vector3[] _position;
        Quaternion[] _rotation;
        readonly Dictionary<string, int> _index = new Dictionary<string, int>();
        float _time, _walkWeight = 1f, _walkTime, _idleTime, _lowest = float.MaxValue;
        bool _down, _gotUp, _reactivated, _nan;
        Vector3 _focus;

        public readonly List<(bool ok, string what)> results = new List<(bool, string)>();
        public readonly System.Text.StringBuilder trace = new System.Text.StringBuilder("t,upper,legs,head_y,hips_y,active\n");
        // name -> worst (or best) value seen in its time window
        readonly Dictionary<string, float> _seen = new Dictionary<string, float>();

        void Start()
        {
            _bones = ragdoll.transform.GetComponentsInChildren<Transform>();
            _twinBones = twin.GetComponentsInChildren<Transform>();
            _position = new Vector3[_bones.Length];
            _rotation = new Quaternion[_bones.Length];
            for (int i = 0; i < _bones.Length; i++) _index[_bones[i].name] = i;
            _focus = ragdoll.transform.position;
        }

        void Update()
        {
            _time += Time.deltaTime;
            Move(Time.deltaTime);
            Pose(ragdoll.transform);
            // The twin copies the animation and the character's place, never the physics.
            twin.SetPositionAndRotation(ragdoll.transform.position, ragdoll.transform.rotation);
            Pose(twin);
            Events();
            Balls();
        }

        void Move(float dt)
        {
            bool walking = _time < DropAt || _time >= ReactivateAt;
            _walkWeight = Mathf.MoveTowards(_walkWeight, walking ? 1f : 0f, dt / 0.6f);
            if (_time >= DropAt && _time < ReactivateAt) _walkWeight = 0f;
            _walkTime += dt * _walkWeight;
            _idleTime += dt;
            var t = ragdoll.transform;
            t.position += t.forward * (WalkSpeed * _walkWeight * dt);
        }

        void Pose(Transform root)
        {
            var bones = root == ragdoll.transform ? _bones : _twinBones;
            var at = root.position;
            var facing = root.rotation;
            idle.SampleAnimation(root.gameObject, _idleTime % idle.length);
            for (int i = 1; i < bones.Length; i++) bones[i].GetLocalPositionAndRotation(out _position[i], out _rotation[i]);
            walk.SampleAnimation(root.gameObject, _walkTime % walk.length);
            for (int i = 1; i < bones.Length; i++)
            {
                bones[i].GetLocalPositionAndRotation(out var p, out var q);
                bones[i].SetLocalPositionAndRotation(Vector3.Lerp(_position[i], p, _walkWeight),
                                                     Quaternion.Slerp(_rotation[i], q, _walkWeight));
            }
            root.SetPositionAndRotation(at, facing);
        }

        void Events()
        {
            foreach (var shot in _shots)
            {
                if (shot.done || _time < shot.at) continue;
                shot.done = true;
                var bone = _bones[_index[shot.bone]];
                var push = ragdoll.transform.TransformDirection(shot.direction.normalized) * shot.impulse;
                if (shot.at == DropAt) ragdoll.Drop();
                ragdoll.Hit(shot.bone, push, bone.position, shot.strength);
            }
            if (!_down && _time >= GetUpAt)
            {
                _down = true;
                ragdoll.GetUp(GetUpBlend);
                _gotUp = true;
            }
            if (!_reactivated && _time >= ReactivateAt)
            {
                _reactivated = true;
                ragdoll.Activate(0.3f);
            }
        }

        // A ball flies in and bounces off, so the viewer sees where each push comes from.
        void Balls()
        {
            const float Flight = 0.35f, After = 0.45f;
            foreach (var shot in _shots)
            {
                float t = _time - shot.at;
                bool show = t > -Flight && t < After;
                if (show && shot.ball == null)
                {
                    var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
                    Destroy(ball.GetComponent<Collider>());
                    ball.GetComponent<Renderer>().sharedMaterial = ballMaterial;
                    ball.transform.localScale = Vector3.one * (shot.at == DropAt ? 0.42f : 0.18f);
                    shot.ball = ball.transform;
                }
                if (shot.ball == null) continue;
                if (!show)
                {
                    shot.ball.gameObject.SetActive(false);
                    continue;
                }
                var direction = ragdoll.transform.TransformDirection(shot.direction.normalized);
                var target = (shot.done ? shot.ball.position : _bones[_index[shot.bone]].position - direction * 0.15f);
                if (t < 0f) shot.ball.position = target + direction * (t * 7f);
                else shot.ball.position += (-direction * 1.5f + Vector3.down * (4f * t)) * Time.deltaTime;
            }
        }

        void Follow()
        {
            // A steady camera that travels with the character's hips.
            var hips = _bones[_index["hips"]].position;
            var want = new Vector3(hips.x, 0f, hips.z);
            _focus = Vector3.Lerp(_focus, want, 1f - Mathf.Exp(-3f * Time.deltaTime));
            view.transform.position = _focus + new Vector3(4.1f, 1.55f, 2.1f);
            view.transform.rotation = Quaternion.LookRotation(_focus + Vector3.up * 0.85f - view.transform.position);
        }

        float Error(string[] names)
        {
            float worst = 0f;
            foreach (var n in names)
                worst = Mathf.Max(worst, Vector3.Distance(_bones[_index[n]].position, _twinBones[_index[n]].position));
            return worst;
        }

        void Keep(string name, float value, float from, float to, bool max = true)
        {
            if (_time < from || _time > to) return;
            if (!_seen.TryGetValue(name, out var old)) _seen[name] = value;
            else _seen[name] = max ? Mathf.Max(old, value) : Mathf.Min(old, value);
        }

        /// <summary>Reads the final pose; call once per frame after the player loop.</summary>
        public void Measure()
        {
            if (_bones == null) return;
            Follow();
            float upper = Error(s_Upper), legs = Error(s_Legs);
            float head = _bones[_index["head"]].position.y, hips = _bones[_index["hips"]].position.y;
            foreach (var b in _bones)
            {
                var p = b.position;
                if (float.IsNaN(p.x + p.y + p.z)) _nan = true;
            }
            // Only bones with a body can be held off the floor; hands, feet and toes have none.
            foreach (var n in s_Bodies) _lowest = Mathf.Min(_lowest, _bones[_index[n]].position.y);
            trace.AppendLine(string.Format(System.Globalization.CultureInfo.InvariantCulture,
                "{0:F3},{1:F4},{2:F4},{3:F3},{4:F3},{5}", _time, upper, legs, head, hips, ragdoll.IsActive ? 1 : 0));
            Keep("spawned bodies", ragdoll.BodyCount, 1f, 1.1f);
            Keep("walk upper error", upper, 1.5f, 3.9f);
            Keep("hit upper error", upper, 4f, 5f);
            Keep("hit legs error", legs, 4f, 5f);
            Keep("recovered upper error", upper, 6.8f, 7.4f);
            Keep("down head height", head, 16.3f, 16.9f);
            Keep("down hips height", hips, 16.3f, 16.9f);
            Keep("after get-up error", Mathf.Max(upper, legs), GetUpAt + GetUpBlend + 0.2f, ReactivateAt - 0.1f);
            Keep("after get-up head height", head, GetUpAt + GetUpBlend + 0.2f, ReactivateAt - 0.1f, false);
            Keep("after get-up active", ragdoll.IsActive ? 1 : 0, GetUpAt + GetUpBlend + 0.2f, ReactivateAt - 0.1f);
            Keep("walk again upper error", upper, 21f, 22.8f);
        }

        public void Judge()
        {
            void Below(string n, float limit) => Result(n, _seen.TryGetValue(n, out var v) && v < limit, v, "<", limit);
            void Above(string n, float limit) => Result(n, _seen.TryGetValue(n, out var v) && v > limit, v, ">", limit);
            void Result(string n, bool ok, float v, string op, float limit) => results.Add((ok, $"{n} = {v:F3} (want {op} {limit})"));
            Above("spawned bodies", 11.5f);
            Below("walk upper error", 0.12f);
            Above("hit upper error", 0.08f);
            Below("hit legs error", 0.01f);
            Below("recovered upper error", 0.12f);
            Below("down head height", 0.6f);
            Below("down hips height", 0.5f);
            Below("after get-up error", 0.002f);
            Above("after get-up head height", 1.35f);
            Below("after get-up active", 0.5f);
            Below("walk again upper error", 0.12f);
            results.Add((_gotUp && !_nan, "no NaN poses"));
            results.Add((_lowest > -0.12f, $"lowest bone = {_lowest:F3} m (want > -0.12)"));
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;

namespace Ages.Nav
{
    public enum NavApplyMode { None, Transform, CharacterController, Rigidbody }

    /// <summary>A moving agent of a NavWorld. MoveTo asks for a path; the world steers it.</summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Navigation/Nav Agent")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed unsafe class NavAgent : MonoBehaviour
    {
        [Tooltip("Empty: a parent's NavWorld, else the first one.")]
        public NavWorld world;
        [Tooltip("How the agent's movement is applied: not at all, to the transform, a character controller or a rigidbody.")]
        public NavApplyMode applyMode = NavApplyMode.Transform;
        [Tooltip("Height of the pivot above the feet.")]
        public float baseOffset;

        [Header("Movement")]
        [Tooltip("Top speed in meters per second.")]
        [Min(0f)] public float maxSpeed = 3.5f;
        [Tooltip("Acceleration in meters per second squared; higher reaches top speed sooner.")]
        [Min(0f)] public float maxAcceleration = 8f;
        [Tooltip("0 uses the world's agent type.")]
        [Min(0f)] public float radius;
        [Tooltip("Distance in meters from the goal at which the agent counts as arrived.")]
        [Min(0f)] public float acceptanceRadius = 0.1f;
        [Tooltip("Turn to face the direction of movement.")]
        public bool faceMovement = true;
        [Tooltip("Turning speed in degrees per second.")]
        [Min(0f)] public float turnSpeed = 540f;
        [Tooltip("Transform mode: keep the feet on the navmesh.")]
        public bool snapToNavMesh = true;

        [Header("Queries and avoidance")]
        [Tooltip("Query filter slot of the world this agent uses for its paths, 0 to 7.")]
        [Range(0, 7)] public int filterSlot;
        [Tooltip("Avoidance profile slot of the world this agent uses, 0 to 7.")]
        [Range(0, 7)] public int avoidanceProfile;
        [Tooltip("Steer around other agents.")]
        public bool avoidOthers = true;
        [Tooltip("Let other agents steer around this one.")]
        public bool isObstacle = true;
        [Tooltip("Stay inside the corridor of the planned path while avoiding.")]
        public bool keepToCorridor = true;
        [Tooltip("No progress for this long makes the agent plan a new path.")] [Min(0.5f)] public float stuckSeconds = 1f;

        ulong _agent;     // a reload disables and re-enables the component, so the agent is added again
        bool _teleported;
        Vector3 _velocity, _last;
        CharacterController _controller;
        Rigidbody _body;

        public AgesNavAgent Handle => new AgesNavAgent { id = _agent };
        public bool IsJoined => _agent != 0 && world != null && world.IsCreated;
        public Vector3 Position => transform.position - Vector3.up * baseOffset;
        public Vector3 Velocity => _velocity;
        public Vector3 DesiredVelocity { get; private set; }
        public Vector3 Facing { get; private set; }
        /// <summary>AGES_NAV_STATUS_*</summary>
        public int Status { get; private set; }
        /// <summary>AGES_NAV_RESULT_*</summary>
        public int Result { get; private set; }
        public float RemainingDistance { get; private set; }

        /// <summary>Path found or failed, arrived, blocked, link reached and so on.</summary>
        public event Action<NavAgent, AgesNavEvent> NavEvent;

        void OnEnable()
        {
            _controller = GetComponent<CharacterController>();
            _body = GetComponent<Rigidbody>();
            _last = transform.position;
            if (Application.isPlaying) Join();
        }

        void Start() { if (Application.isPlaying) Join(); }

        void OnDisable()
        {
            if (world != null && _agent != 0) world.Remove(Handle);
            _agent = 0;
            _velocity = DesiredVelocity = Vector3.zero;
        }

        /// <summary>Adds the agent to its world. Safe to call again.</summary>
        public bool Join()
        {
            if (world == null) world = NavWorld.For(this);
            if (world == null || !world.IsCreated) return false;
            if (_agent != 0) world.Adopt(this, Handle);
            else _agent = world.Add(this, Parameters()).id;
            return true;
        }

        public AgesNavAgentParams Parameters()
        {
            uint flags = 0;
            if (avoidOthers) flags |= AgesNavH.AGES_NAV_AGENT_AVOID;
            if (isObstacle) flags |= AgesNavH.AGES_NAV_AGENT_OBSTACLE;
            if (keepToCorridor) flags |= AgesNavH.AGES_NAV_AGENT_CORRIDOR;
            return new AgesNavAgentParams
            {
                size = (uint)sizeof(AgesNavAgentParams),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                max_speed_m = maxSpeed,
                max_accel_m = maxAcceleration,
                radius_m = radius > 0f ? radius : world != null && world.agentType != null ? world.agentType.radius : 0.35f,
                acceptance_radius_m = acceptanceRadius,
                look_ahead_s = 1f,
                reaction_s = 0.3f,
                block_check_interval_s = 0.5f,
                block_min_move_m = 0.1f,
                block_sample_count = Mathf.Clamp(Mathf.RoundToInt(stuckSeconds / 0.5f) + 1, 2, 16),
                filter_slot = (uint)filterSlot,
                flags = flags,
                avoid_profile = (uint)avoidanceProfile,
            };
        }

        /// <summary>Pushes changed settings to the running agent.</summary>
        public void ApplyParameters()
        {
            if (!IsJoined) return;
            NavWorld.System.Complete();
            var p = Parameters();
            NavWorld.Check(NavWorld.System.Api.agent_set_params(NavWorld.System.Context, world.Handle, Handle, &p),
                "agent_set_params");
        }

        void OnValidate()
        {
            if (Application.isPlaying) ApplyParameters();
        }

        public bool MoveTo(Vector3 goal, bool stopAtGoal = true, bool allowPartial = true)
        {
            if (!IsJoined && !Join()) return false;
            NavWorld.System.Complete();
            var move = new AgesNavMove
            {
                agent = Handle,
                goal = goal.ToAges(),
                flags = (stopAtGoal ? AgesNavH.AGES_NAV_MOVE_STOP_AT_GOAL : 0u) |
                        (allowPartial ? AgesNavH.AGES_NAV_MOVE_ALLOW_PARTIAL : 0u),
                acceptance_radius_m = acceptanceRadius,
            };
            var view = new AgesCview { data = &move, count = 1, stride = (uint)sizeof(AgesNavMove) };
            NavWorld.Check(NavWorld.System.Api.agents_move(NavWorld.System.Context, world.Handle, view), "agents_move");
            return true;
        }

        public void Stop()
        {
            if (!IsJoined) return;
            NavWorld.System.Complete();
            var agent = Handle;
            var view = new AgesCview { data = &agent, count = 1, stride = (uint)sizeof(AgesNavAgent) };
            NavWorld.Check(NavWorld.System.Api.agents_stop(NavWorld.System.Context, world.Handle, view), "agents_stop");
        }

        /// <summary>Call after a smart link's traversal has ended.</summary>
        public void FinishLink(bool success = true)
        {
            if (!IsJoined) return;
            NavWorld.System.Complete();
            NavWorld.Check(NavWorld.System.Api.agents_finish_link(NavWorld.System.Context, world.Handle, Handle,
                success ? 1u : 0u), "agents_finish_link");
        }

        /// <summary>Moves the agent without it counting as movement.</summary>
        public void Warp(Vector3 position)
        {
            transform.position = position + Vector3.up * baseOffset;
            _last = transform.position;
            _velocity = Vector3.zero;
            _teleported = true;
        }

        /// <summary>The remaining path's points.</summary>
        public void ReadPath(List<Vector3> path)
        {
            path.Clear();
            if (!IsJoined) return;
            NavWorld.System.Complete();
            var points = stackalloc AgesNavPathPoint[(int)AgesNavH.AGES_NAV_MAX_PATH_POINTS];
            var view = new AgesView
            {
                data = points, count = AgesNavH.AGES_NAV_MAX_PATH_POINTS, stride = (uint)sizeof(AgesNavPathPoint),
            };
            uint count = 0;
            if (NavWorld.System.Api.agent_read_path(NavWorld.System.Context, world.Handle, Handle, view, &count) < 0) return;
            for (int i = 0; i < count; i++) path.Add(points[i].position.ToUnity());
        }

        internal bool ConsumeTeleport()
        {
            bool t = _teleported;
            _teleported = false;
            return t;
        }

        internal void Raise(in AgesNavEvent e) => NavEvent?.Invoke(this, e);

        /// <summary>
        /// Moves along the navmesh surface only: an agent that is off the mesh (spawned or pushed there) is put
        /// on its nearest point first; a step that meets a boundary stops there and slides along it.
        /// </summary>
        Vector3 ConstrainToNavMesh(Vector3 from, Vector3 to)
        {
            var extentsNear = new Vector3(0.05f, 1f, 0.05f);
            if (!world.TrySamplePosition(from, extentsNear, out var start, filterSlot))
            {
                if (!world.TrySamplePosition(from, new Vector3(3f, 2f, 3f), out start, filterSlot)) return to;
                to += start - from;
            }
            if (DesiredVelocity == Vector3.zero) return start;
            var end = to;
            if (world.Raycast(start, end, out var hit, out var normal, filterSlot))
            {
                normal.y = 0f;
                var rest = end - hit;
                rest.y = 0f;
                if (normal.sqrMagnitude > 1e-6f) rest -= Vector3.Dot(rest, normal.normalized) * normal.normalized;
                end = hit;
                if (rest.sqrMagnitude > 1e-8f && world.Raycast(hit, hit + rest, out var slid, out _, filterSlot)) end = slid;
                else if (rest.sqrMagnitude > 1e-8f) end = hit + rest;
            }
            if (world.TrySamplePosition(end, new Vector3(0.1f, 1f, 0.1f), out var onMesh, filterSlot)) end.y = onMesh.y;
            return end;
        }

        internal void Apply(in AgesNavAgentOutput output, float dt)
        {
            DesiredVelocity = output.desired_velocity.ToUnity();
            Facing = output.facing.ToUnity();
            Status = output.status;
            Result = output.result;
            RemainingDistance = output.distance_to_goal;
            switch (applyMode)
            {
                case NavApplyMode.Transform:
                    var from = Position;
                    var position = from + DesiredVelocity * dt;
                    if (snapToNavMesh) position = ConstrainToNavMesh(from, position);
                    transform.position = position + Vector3.up * baseOffset;
                    _velocity = DesiredVelocity;
                    break;
                case NavApplyMode.CharacterController:
                    if (_controller != null) _controller.SimpleMove(DesiredVelocity);
                    _velocity = _controller != null ? _controller.velocity : Vector3.zero;
                    break;
                case NavApplyMode.Rigidbody:
                    if (_body == null) break;
                    _body.linearVelocity = new Vector3(DesiredVelocity.x, _body.linearVelocity.y, DesiredVelocity.z);
                    _velocity = _body.linearVelocity;
                    break;
                default:
                    _velocity = (transform.position - _last) / dt;
                    break;
            }
            _last = transform.position;
            var flat = new Vector3(Facing.x, 0f, Facing.z);
            if (faceMovement && applyMode != NavApplyMode.None && flat.sqrMagnitude > 1e-6f)
                transform.rotation = Quaternion.RotateTowards(transform.rotation, Quaternion.LookRotation(flat), turnSpeed * dt);
        }
    }
}

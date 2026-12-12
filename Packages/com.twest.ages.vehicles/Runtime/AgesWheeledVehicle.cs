// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Vehicles
{
    public enum GearOverride { FromSetup, Manual, Automatic }

    /// <summary>
    /// A wheeled vehicle driven by ages_vehicle on this GameObject's Rigidbody. Wheels
    /// are the <see cref="AgesVehicleWheel"/> children. Set the inputs from your own
    /// scripts; the library smooths them as the input response asset says.
    /// </summary>
    [AddComponentMenu("AGES/Vehicles/Wheeled Vehicle")]
    [RequireComponent(typeof(Rigidbody))]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.vehicles/Editor/Icons/AgesWheeledVehicle.png")]
    [HelpURL("Packages/com.twest.ages.vehicles/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe class AgesWheeledVehicle : MonoBehaviour
    {
        [Tooltip("Setup asset with the chassis, drivetrain, wheels and parts of this vehicle.")]
        public VehicleSetupAsset setup;

        [Header("Rigidbody")]
        [Tooltip("Use the center of mass below instead of the one from the colliders.")]
        public bool overrideCentreOfMass;
        [AgesUnit("m"), Tooltip("Local space.")] public Vector3 centreOfMass;
        [Tooltip("Scales the inertia tensor from the colliders: x pitch, y yaw, z roll.")]
        public Vector3 inertiaScale = Vector3.one;

        [Header("Wheel traces")]
        [Tooltip("Layers the wheels can drive on. The vehicle's own colliders are always ignored.")]
        public LayerMask traceMask = Physics.DefaultRaycastLayers;

        // -- inputs ---------------------------------------------------------------
        /// <summary>-1..1, positive toward the right.</summary>
        public float Steering { get; set; }
        /// <summary>0..1.</summary>
        public float Throttle { get; set; }
        /// <summary>0..1. With auto-reverse, holding it at a standstill selects reverse.</summary>
        public float Brake { get; set; }
        /// <summary>0..1.</summary>
        public float Handbrake { get; set; }
        public float Pitch { get; set; }
        public float Roll { get; set; }
        public float Yaw { get; set; }
        /// <summary>Holds the parking brake (needs the Park Enabled drive flag).</summary>
        public bool Parking { get; set; }
        public GearOverride Gears { get; set; }

        uint _edges;
        int _targetGear;

        public void ShiftUp() => _edges |= AgesVehicleH.AGES_VEHICLE_INPUT_GEAR_UP;
        public void ShiftDown() => _edges |= AgesVehicleH.AGES_VEHICLE_INPUT_GEAR_DOWN;

        /// <summary>Selects a gear: below 0 reverse, 0 neutral, above 0 forward.</summary>
        public void SetGear(int gear, bool immediate = false)
        {
            _targetGear = gear;
            _edges |= AgesVehicleH.AGES_VEHICLE_INPUT_SET_GEAR | (immediate ? AgesVehicleH.AGES_VEHICLE_INPUT_SET_GEAR_IMMEDIATE : 0);
        }

        // -- events ---------------------------------------------------------------
        public event Action<int, int> GearChanged;
        /// <summary>Wheel, true on contact begin, and the surface id.</summary>
        public event Action<AgesVehicleWheel, bool, uint> WheelContactChanged;
        public event Action Slept;
        public event Action Woke;

        // -- state ------------------------------------------------------------------
        readonly List<AgesVehicleWheel> _wheels = new List<AgesVehicleWheel>(8);
        Rigidbody _body;
        AgesVehicleTelemetry _telemetry;
        bool _telemetryStale = true, _teleported, _warned;

        internal AgesVehicleWorldHost Host;
        internal ulong HandleId;
        internal ulong User;
        internal bool SetupDirty;

        public Rigidbody Body => _body != null ? _body : (_body = GetComponent<Rigidbody>());
        public IReadOnlyList<AgesVehicleWheel> Wheels => _wheels;
        /// <summary>The native vehicle exists.</summary>
        public bool IsSimulating => HandleId != 0;
        public AgesVehicleHandle Handle => new AgesVehicleHandle { id = HandleId };
        static ulong s_NextDebugId;
        /// <summary>A per-session number for debug pickers.</summary>
        public ulong DebugId { get; } = ++s_NextDebugId;
        public AgesVehicleWorldHost WorldHost => Host;

        public int CurrentGear => Telemetry.gear;
        public float EngineRpm => Telemetry.engine_rpm;
        /// <summary>Metres per second along the vehicle's forward axis.</summary>
        public float ForwardSpeed => Telemetry.forward_speed;
        public float SpeedKmh => Telemetry.forward_speed * 3.6f;
        public bool IsAsleep => (Telemetry.flags & AgesVehicleH.AGES_VEHICLE_TELEMETRY_ASLEEP) != 0;
        public bool IsAirborne => (Telemetry.flags & AgesVehicleH.AGES_VEHICLE_TELEMETRY_IN_AIR) != 0;

        /// <summary>The last step's telemetry; fetched once per step on first use.</summary>
        public ref readonly AgesVehicleTelemetry Telemetry
        {
            get
            {
                if (_telemetryStale && IsSimulating)
                {
                    var h = VehicleSystem.Handle;
                    var t = new AgesVehicleTelemetry { size = (uint)sizeof(AgesVehicleTelemetry), version = AgesVehicleH.AGES_VEHICLE_TELEMETRY_VERSION };
                    h.Complete();
                    if (h.Api.vehicle_get_telemetry(h.Context, Host.NativeWorld, Handle, &t) >= 0) _telemetry = t;
                    _telemetryStale = false;
                }
                return ref _telemetry;
            }
        }

        void OnEnable()
        {
            if (Application.isPlaying) AgesVehicleWorldHost.For(gameObject.scene).Add(this);
        }

        void OnDisable()
        {
            if (Host != null) Host.Remove(this);
        }

        void OnValidate() => SetupDirty = true;

        void CollectWheels()
        {
            _wheels.Clear();
            GetComponentsInChildren(false, _wheels);
            for (int i = _wheels.Count - 1; i >= 0; i--)
                if (_wheels[i].GetComponentInParent<AgesWheeledVehicle>() != this) _wheels.RemoveAt(i);
        }

        /// <summary>Creates the native vehicle in the host's world. False (and a log) if the setup is incomplete.</summary>
        internal bool CreateNative(AgesVehicleWorldHost host, ulong user)
        {
            CollectWheels();
            string problem = Problem();
            if (problem != null)
            {
                if (!_warned) Debug.LogWarning($"[ages:vehicle] {name} is not simulated: {problem}", this);
                _warned = true;
                return false;
            }
            Host = host;
            User = user;
            var h = VehicleSystem.Handle;
            foreach (var w in _wheels) w.CaptureRest(this);
            ApplyRigidbody();
            using (var scratch = new DescScratch())
            {
                var desc = Bake(scratch);
                AgesVehicleHandle handle;
                h.Complete();
                int r = h.Api.vehicle_create(h.Context, host.NativeWorld, &desc, user, &handle);
                AgesHost.DrainLog();
                if (r < 0)
                {
                    Debug.LogError($"[ages:vehicle] {name}: vehicle_create failed: {AgesCore.ResultName(r)}", this);
                    foreach (var w in _wheels) w.Release();
                    Host = null;
                    return false;
                }
                HandleId = handle.id;
            }
            SetupDirty = false;
            _telemetryStale = true;
            _telemetry = default;
            _warned = false;
            return true;
        }

        string Problem()
        {
            if (setup == null) return "no Vehicle Setup is assigned";
            if (_wheels.Count > AgesVehicleH.AGES_VEHICLE_MAX_WHEELS) return $"more than {AgesVehicleH.AGES_VEHICLE_MAX_WHEELS} wheels";
            foreach (var w in _wheels)
                if (w.setup == null) return $"wheel {w.name} has no Wheel Setup";
            return null;
        }

        AgesVehicleDesc Bake(DescScratch scratch)
        {
            var wheels = scratch.Alloc<AgesVehicleWheelDesc>(_wheels.Count);
            float middle = 0;
            foreach (var w in _wheels) middle += w.RestPosition.z;
            if (_wheels.Count > 0) middle /= _wheels.Count;
            for (int i = 0; i < _wheels.Count; i++)
            {
                var w = _wheels[i];
                wheels[i] = w.setup.Bake(w.RestPosition, AxleOf(w, middle), scratch);
            }
            return setup.Bake(wheels, _wheels.Count, scratch);
        }

        static int AxleOf(AgesVehicleWheel w, float middle)
        {
            switch (w.axle)
            {
                case AxleMode.Front: return AgesVehicleH.AGES_VEHICLE_AXLE_FRONT;
                case AxleMode.Rear: return AgesVehicleH.AGES_VEHICLE_AXLE_REAR;
                case AxleMode.None: return AgesVehicleH.AGES_VEHICLE_AXLE_UNDEFINED;
            }
            float z = w.RestPosition.z - middle;
            return z > 0.05f ? AgesVehicleH.AGES_VEHICLE_AXLE_FRONT
                : z < -0.05f ? AgesVehicleH.AGES_VEHICLE_AXLE_REAR
                : AgesVehicleH.AGES_VEHICLE_AXLE_UNDEFINED;
        }

        void ApplyRigidbody()
        {
            var rb = Body;
            if (overrideCentreOfMass) rb.centerOfMass = centreOfMass;
            else rb.ResetCenterOfMass();
            rb.ResetInertiaTensor();
            if (inertiaScale != Vector3.one) rb.inertiaTensor = Vector3.Scale(rb.inertiaTensor, inertiaScale);
        }

        /// <summary>Live retune: sends the setup again. Dynamic state carries over when the wheel count is unchanged.</summary>
        public void ApplySetup()
        {
            if (!IsSimulating) return;
            SetupDirty = false;
            // A changed set of wheels means a new native vehicle.
            int before = _wheels.Count;
            var kept = _wheels.ToArray();
            CollectWheels();
            if (_wheels.Count != before)
            {
                foreach (var w in kept) w.Release();
                var host = Host;
                host.Remove(this);
                host.Add(this);
                return;
            }
            if (Problem() != null) return;
            foreach (var w in _wheels) w.CaptureRest(this);
            ApplyRigidbody();
            var h = VehicleSystem.Handle;
            using var scratch = new DescScratch();
            var desc = Bake(scratch);
            h.Complete();
            int r = h.Api.vehicle_set_desc(h.Context, Host.NativeWorld, Handle, &desc);
            AgesHost.DrainLog();
            if (r < 0) Debug.LogWarning($"[ages:vehicle] {name}: vehicle_set_desc rejected the setup ({AgesCore.ResultName(r)}); the previous one stays", this);
        }

        /// <summary>Respawn: wheels stopped, suspension at rest, engine idling, awake.</summary>
        public void ResetVehicle()
        {
            Steering = Throttle = Brake = Handbrake = Pitch = Roll = Yaw = 0;
            _edges = 0;
            _telemetryStale = true;
            if (!IsSimulating) return;
            var h = VehicleSystem.Handle;
            h.Complete();
            AgesCore.Check(h.Api.vehicle_reset(h.Context, Host.NativeWorld, Handle), "vehicle_reset");
        }

        /// <summary>Moves the vehicle without carrying velocity history over.</summary>
        public void Teleport(Vector3 position, Quaternion rotation, bool resetVehicle = true)
        {
            var rb = Body;
            transform.SetPositionAndRotation(position, rotation);
            rb.position = position;
            rb.rotation = rotation;
            if (!rb.isKinematic)
            {
                rb.linearVelocity = Vector3.zero;
                rb.angularVelocity = Vector3.zero;
            }
            rb.WakeUp();
            _teleported = true;
            if (resetVehicle) ResetVehicle();
        }

        /// <summary>External drive and brake torques in N·m per wheel (see Wheel Setup, External torque combine). Null = zeros.</summary>
        public void SetWheelTorques(float[] drive, float[] brake)
        {
            if (!IsSimulating) return;
            if ((drive != null && drive.Length != _wheels.Count) || (brake != null && brake.Length != _wheels.Count))
                throw new ArgumentException($"expected {_wheels.Count} torques per array");
            var h = VehicleSystem.Handle;
            h.Complete();
            fixed (float* d = drive)
            fixed (float* b = brake)
                AgesCore.Check(h.Api.vehicle_set_wheel_torques(h.Context, Host.NativeWorld, Handle, d, b, (uint)_wheels.Count), "vehicle_set_wheel_torques");
        }

        internal AgesVehicleInput ConsumeInput()
        {
            uint flags = _edges;
            if (Parking) flags |= AgesVehicleH.AGES_VEHICLE_INPUT_PARKING;
            if (Gears == GearOverride.Manual) flags |= AgesVehicleH.AGES_VEHICLE_INPUT_MANUAL_GEARS;
            else if (Gears == GearOverride.Automatic) flags |= AgesVehicleH.AGES_VEHICLE_INPUT_AUTOMATIC_GEARS;
            _edges = 0;
            return new AgesVehicleInput
            {
                steering = Mathf.Clamp(Steering, -1, 1),
                throttle = Mathf.Clamp01(Throttle),
                brake = Mathf.Clamp01(Brake),
                handbrake = Mathf.Clamp01(Handbrake),
                pitch = Mathf.Clamp(Pitch, -1, 1),
                roll = Mathf.Clamp(Roll, -1, 1),
                yaw = Mathf.Clamp(Yaw, -1, 1),
                flags = flags,
                target_gear = _targetGear,
            };
        }

        internal AgesVehicleBody ConsumeBodyState()
        {
            var rb = Body;
            uint flags = rb.IsSleeping() ? AgesVehicleH.AGES_VEHICLE_BODY_SLEEPING : 0;
            if (_teleported) flags |= AgesVehicleH.AGES_VEHICLE_BODY_TELEPORTED;
            _teleported = false;
            return new AgesVehicleBody
            {
                transform = new AgesTransform
                {
                    rot = VehicleMath.ToAges(rb.rotation),
                    pos = VehicleMath.ToAges(rb.position),
                    scale = new AgesVec3 { x = 1, y = 1, z = 1 },
                },
                linear_velocity = VehicleMath.ToAges(rb.linearVelocity),
                angular_velocity = VehicleMath.ToAges(rb.angularVelocity),
                center_of_mass = VehicleMath.ToAges(rb.worldCenterOfMass),
                mass = rb.mass,
                flags = flags,
            };
        }

        internal void Stepped() => _telemetryStale = true;

        internal void Raise(in AgesVehicleEvent e)
        {
            switch (e.kind)
            {
                case AgesVehicleH.AGES_VEHICLE_EVENT_GEAR_CHANGED:
                    GearChanged?.Invoke(e.from_gear, e.to_gear);
                    break;
                case AgesVehicleH.AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN:
                case AgesVehicleH.AGES_VEHICLE_EVENT_WHEEL_CONTACT_END:
                    if (e.wheel < _wheels.Count)
                        WheelContactChanged?.Invoke(_wheels[(int)e.wheel], e.kind == AgesVehicleH.AGES_VEHICLE_EVENT_WHEEL_CONTACT_BEGIN, e.surface);
                    break;
                case AgesVehicleH.AGES_VEHICLE_EVENT_SLEEP:
                    Slept?.Invoke();
                    break;
                case AgesVehicleH.AGES_VEHICLE_EVENT_WAKE:
                    Woke?.Invoke();
                    break;
            }
        }

        /// <summary>Forgets the native vehicle (it is destroyed by the host).</summary>
        internal void Detach()
        {
            HandleId = 0;
            Host = null;
            _telemetryStale = true;
            _telemetry = default;
            foreach (var w in _wheels)
                if (w != null) w.Release();
        }
    }
}

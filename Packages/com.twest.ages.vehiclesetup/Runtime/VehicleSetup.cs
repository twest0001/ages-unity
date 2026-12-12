// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Vehicles;
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>One thing a vehicle needs, with a look-first check and the change that does it.</summary>
    public sealed class VehicleSetupStep
    {
        public string Id, Name, Detail;
        public Func<bool> IsDone;
        /// <summary>Null when the step cannot be done automatically.</summary>
        public Action Apply;
        public string Problem;
    }

    /// <summary>What the one-click vehicle setup does.</summary>
    [Serializable]
    public sealed class VehicleSetupOptions
    {
        [Tooltip("The handling preset.")] public VehiclePresetKind kind = VehiclePresetKind.Pickup;
        [Tooltip("The physics that drives the vehicle.")] public VehicleBackend backend = VehicleBackend.AgesVehicles;
        [Tooltip("Total mass in kg. 0: from the preset.")] [Min(0)] public float mass;
        [Tooltip("Add seats and exit points.")] public bool seats = true;
        [Tooltip("Add tow hitch, recovery eyes, tow rope and winch.")] public bool attachPoints = true;
        [Tooltip("The model faces -Z instead of +Z.")] public bool forwardIsMinusZ;
        [Tooltip("Save the AGES setup assets here (the editor sets this to a persist function).")]
        [NonSerialized] public Func<ScriptableObject, string, ScriptableObject> persist;
    }

    /// <summary>
    /// The one-click vehicle setup: finds the wheels, adds a body collider and Rigidbody, builds the AGES vehicle (or
    /// wheel colliders) from a handling preset, then adds the controller, seats with exit points, tow and winch
    /// attach points and, for a bucket truck, the boom. Every step looks first, so a second run changes nothing.
    /// </summary>
    public static class VehicleSetup
    {
        public const string BodyColliderName = "Body Collider";

        /// <summary>Adds a component; the editor swaps this for an Undo-recorded add.</summary>
        public static Func<GameObject, Type, Component> ComponentAdder = (go, type) => go.AddComponent(type);

        static T Add<T>(GameObject go) where T : Component => (T)ComponentAdder(go, typeof(T));

        // Unity's overloaded null makes `GetComponent<T>() ?? Add<T>()` return a dead object, so test explicitly.
        static T GetOrAdd<T>(GameObject go) where T : Component { var c = go.GetComponent<T>(); return c != null ? c : Add<T>(go); }

        public static List<VehicleSetupStep> Steps(GameObject root, VehicleSetupOptions o = null)
        {
            o ??= new VehicleSetupOptions();
            var preset = VehiclePreset.Get(o.kind);
            var steps = new List<VehicleSetupStep>();
            var wheels = Detected(root, o);

            steps.Add(new VehicleSetupStep
            {
                Id = "wheels", Name = "Wheels found",
                Detail = "Wheels are found by name (wheel, tire) or by shape: round, narrow, low and out at the sides.",
                IsDone = () => HasWheels(root) || Detected(root, o).Count >= 2,
                Problem = wheels.Count >= 2 ? null : "No wheels found. Name the wheel parts 'wheel' or 'tire', or check that the model has meshes under this object.",
            });
            steps.Add(new VehicleSetupStep
            {
                Id = "body", Name = "Body and mass",
                Detail = "A Rigidbody with the preset's mass and a box collider around the body.",
                IsDone = () => root.GetComponent<Rigidbody>() != null && HasBodyCollider(root),
                Apply = () => AddBody(root, o, preset),
            });
            steps.Add(new VehicleSetupStep
            {
                Id = "physics", Name = o.backend == VehicleBackend.AgesVehicles ? "AGES vehicle physics" : "Wheel colliders",
                Detail = o.backend == VehicleBackend.AgesVehicles
                    ? "An AGES vehicle with a wheel on each wheel position, engine, gearbox, steering and suspension from the preset."
                    : "A wheel collider at each wheel with suspension and grip from the preset.",
                IsDone = () => PhysicsDone(root, o),
                Apply = () => AddPhysics(root, o, preset),
            });
            steps.Add(new VehicleSetupStep
            {
                Id = "controller", Name = "Vehicle controller",
                Detail = "One set of inputs for either physics: throttle, steering, brake, handbrake.",
                IsDone = () => root.GetComponent<VehicleController>() != null,
                Apply = () => AddController(root, o, preset),
            });
            if (o.seats)
                steps.Add(new VehicleSetupStep
                {
                    Id = "seats", Name = "Seats and exits",
                    Detail = "A driver seat and a passenger seat, each with an exit point beside the door.",
                    IsDone = () => { var s = root.GetComponent<VehicleSeats>(); return s != null && s.seats.Count > 0; },
                    Apply = () => AddSeats(root, o, preset),
                });
            if (o.attachPoints)
                steps.Add(new VehicleSetupStep
                {
                    Id = "attach", Name = "Tow and winch points",
                    Detail = "A tow hitch at the back, recovery eyes and a winch drum at the front, with a tow rope and a winch.",
                    IsDone = () => root.GetComponent<VehicleTow>() != null && root.GetComponent<VehicleWinch>() != null,
                    Apply = () => AddAttach(root, o),
                });
            if (preset.hasBoom || o.kind == VehiclePresetKind.BucketTruck)
                steps.Add(new VehicleSetupStep
                {
                    Id = "boom", Name = "Boom and basket",
                    Detail = "The turret, boom sections and basket found by name and wired up with limits, outriggers and a level basket.",
                    IsDone = () => { var b = root.GetComponent<BucketBoom>(); return b != null && b.HasParts; },
                    Apply = () => AddBoom(root, o),
                    Problem = null,
                });
            return steps;
        }

        public static (List<string> done, List<string> problems) Run(GameObject root, VehicleSetupOptions o = null)
        {
            var done = new List<string>();
            var problems = new List<string>();
            bool wasActive = root.activeSelf;
            // A vehicle that is already running must not register half set up.
            if (Application.isPlaying && wasActive) root.SetActive(false);
            try
            {
                foreach (var step in Steps(root, o))
                {
                    if (step.IsDone()) continue;
                    if (step.Apply == null) { problems.Add($"{step.Name}: {step.Problem}"); continue; }
                    try { step.Apply(); done.Add(step.Name); }
                    catch (Exception e) { problems.Add($"{step.Name}: {e.Message}"); }
                }
            }
            finally { if (Application.isPlaying && wasActive) root.SetActive(true); }
            return (done, problems);
        }

        public static bool IsReady(GameObject root, VehicleSetupOptions o = null)
        {
            foreach (var step in Steps(root, o)) if (!step.IsDone()) return false;
            return true;
        }

        // ---- detection -------------------------------------------------------------------------------------------

        static List<WheelCandidate> Detected(GameObject root, VehicleSetupOptions o)
        {
            var list = VehicleWheelFinder.Find(root, o.forwardIsMinusZ);
            VehicleWheelFinder.CheckPivots(root, list);
            return list;
        }

        static bool HasWheels(GameObject root) =>
            root.GetComponentsInChildren<AgesVehicleWheel>(true).Length >= 2 || root.GetComponentsInChildren<WheelCollider>(true).Length >= 2;

        static bool HasBodyCollider(GameObject root)
        {
            foreach (var c in root.GetComponentsInChildren<Collider>(true))
                if (!(c is WheelCollider) && !c.isTrigger) return true;
            return false;
        }

        static bool PhysicsDone(GameObject root, VehicleSetupOptions o)
        {
            if (o.backend == VehicleBackend.AgesVehicles)
            {
                var v = root.GetComponent<AgesWheeledVehicle>();
                return v != null && v.setup != null && root.GetComponentsInChildren<AgesVehicleWheel>(true).Length >= 2;
            }
            return root.GetComponentsInChildren<WheelCollider>(true).Length >= 2;
        }

        // ---- steps -----------------------------------------------------------------------------------------------

        static void AddBody(GameObject root, VehicleSetupOptions o, VehiclePreset preset)
        {
            var wheels = Detected(root, o);
            var rb = GetOrAdd<Rigidbody>(root);
            rb.mass = o.mass > 0f ? o.mass : preset.mass;
            rb.interpolation = RigidbodyInterpolation.Interpolate;
            rb.collisionDetectionMode = CollisionDetectionMode.ContinuousDynamic;
            rb.angularDamping = 0.05f;
            rb.linearDamping = 0f;
            if (HasBodyCollider(root)) return;
            var b = VehicleWheelFinder.BodyBounds(root, wheels, out bool any);
            if (!any) throw new InvalidOperationException("the model has no meshes to fit a collider to");
            // A wheel-free box, but not lower than the wheels' hubs so the body never drags on the ground.
            float bottom = b.min.y;
            if (wheels.Count > 0)
            {
                float hub = float.MaxValue;
                foreach (var w in wheels) hub = Mathf.Min(hub, w.centre.y);
                bottom = Mathf.Max(bottom, hub - 0.05f);
            }
            var go = new GameObject(BodyColliderName);
            go.transform.SetParent(root.transform, false);
            var box = go.AddComponent<BoxCollider>();
            float top = b.max.y;
            box.center = new Vector3(b.center.x, (bottom + top) * 0.5f, b.center.z);
            box.size = new Vector3(b.size.x, Mathf.Max(0.2f, top - bottom), b.size.z);
        }

        static void AddPhysics(GameObject root, VehicleSetupOptions o, VehiclePreset preset)
        {
            var wheels = Detected(root, o);
            if (wheels.Count < 2) throw new InvalidOperationException("no wheels found");
            if (o.backend == VehicleBackend.AgesVehicles) BuildAges(root, o, preset, wheels);
            else BuildWheelColliders(root, o, preset, wheels);
        }

        /// <summary>Gives each wheel an anchor at its centre and a pivot node that holds the model parts, so the model spins about its centre.</summary>
        static Transform Anchor(GameObject root, WheelCandidate w, string name, out Transform visual)
        {
            var anchor = new GameObject(name).transform;
            anchor.SetParent(root.transform, false);
            anchor.localPosition = w.centre;
            anchor.localRotation = Quaternion.identity;
            if (w.sharesModelWith != null) { visual = null; return anchor; } // the other wheel's pivot turns the shared mesh
            var pivot = new GameObject(name + " Model").transform;
            pivot.SetParent(w.nodes[0].parent != null ? w.nodes[0].parent : root.transform, true);
            pivot.position = anchor.position;
            pivot.rotation = root.transform.rotation;
            foreach (var n in w.nodes) n.SetParent(pivot, true);
            visual = pivot;
            return anchor;
        }

        static void BuildAges(GameObject root, VehicleSetupOptions o, VehiclePreset p, List<WheelCandidate> wheels)
        {
            var vehicle = GetOrAdd<AgesWheeledVehicle>(root);
            bool existing = root.GetComponentsInChildren<AgesVehicleWheel>(true).Length >= 2;
            var persist = o.persist;
            T Make<T>(string name, Action<T> fill) where T : ScriptableObject
            {
                var a = ScriptableObject.CreateInstance<T>();
                a.name = name;
                fill(a);
                return persist == null ? a : (T)persist(a, name);
            }
            string n = root.name;
            var engine = Make<EngineSetupAsset>(n + " Engine", e =>
            {
                e.maxTorque = p.engineTorque; e.maxRpm = p.maxRpm; e.idleRpm = p.idleRpm;
                e.torqueCurve = new AnimationCurve(new Keyframe(0f, p.engineTorque * 0.65f), new Keyframe(p.maxRpm * 0.25f, p.engineTorque * 0.9f),
                    new Keyframe(p.maxRpm * 0.5f, p.engineTorque), new Keyframe(p.maxRpm * 0.8f, p.engineTorque * 0.85f), new Keyframe(p.maxRpm, p.engineTorque * 0.6f));
            });
            var gearbox = Make<TransmissionSetupAsset>(n + " Gearbox", t =>
            {
                t.forwardRatios = p.gears; t.reverseRatios = new[] { p.reverseGear }; t.finalDriveRatio = p.finalDrive;
                t.changeUpRpm = p.changeUpRpm; t.changeDownRpm = p.changeDownRpm; t.gearChangeTime = p.kind == VehiclePresetKind.Pickup ? 0.3f : 0.5f;
                t.autoReverse = true;
            });
            var steering = Make<SteeringSetupAsset>(n + " Steering", s => s.type = SteeringType.Ackermann);

            float radius = 0f, width = 0f;
            foreach (var w in wheels) { radius += w.radius; width += w.width; }
            radius /= wheels.Count; width /= wheels.Count;
            int count = wheels.Count;
            float spring = p.SpringRate(count);
            float brake = p.BrakeTorque(count, radius);
            WheelSetupAsset Wheel(string name, bool front)
            {
                return Make<WheelSetupAsset>(n + " " + name, a =>
                {
                    a.radius = radius; a.width = Mathf.Max(0.05f, width); a.mass = 20f + radius * 60f;
                    var f = WheelFlags.Brake | WheelFlags.Abs;
                    if (front) f |= WheelFlags.Steering;
                    if (!front) f |= WheelFlags.Handbrake | WheelFlags.TractionControl;
                    if (p.allWheelDrive || !front) f |= WheelFlags.Engine;
                    a.flags = f;
                    a.springRate = spring; a.maxRaise = p.maxRaise; a.maxDrop = p.maxDrop; a.dampingRatio = p.dampingRatio; a.rollbarScaling = p.rollbar;
                    a.maxSteerAngle = p.maxSteer; a.maxBrakeTorque = brake; a.maxHandbrakeTorque = brake * 1.6f;
                    a.corneringStiffness = p.corneringStiffness;
                });
            }
            var front = Wheel("Front Wheel", true);
            var rear = Wheel("Rear Wheel", false);
            var setup = Make<VehicleSetupAsset>(n + " Setup", v =>
            {
                v.engine = engine; v.transmission = gearbox; v.steering = steering;
                v.differential = p.allWheelDrive ? Differential.AllWheelDrive : Differential.RearWheelDrive;
                v.frontRearSplit = p.rearBias; v.dragArea = p.dragArea; v.dragCoefficient = p.dragCoefficient;
            });
            vehicle.setup = setup;
            vehicle.overrideCentreOfMass = true;
            vehicle.centreOfMass = CentreOfMass(root, o, p, wheels);
            if (existing) return;
            foreach (var w in wheels)
            {
                var anchor = Anchor(root, w, "Wheel " + w.Label, out var visual);
                var comp = Add<AgesVehicleWheel>(anchor.gameObject);
                comp.setup = w.front ? front : rear;
                comp.axle = w.front ? AxleMode.Front : AxleMode.Rear;
                comp.visual = visual;
            }
        }

        static Vector3 CentreOfMass(GameObject root, VehicleSetupOptions o, VehiclePreset p, List<WheelCandidate> wheels)
        {
            var b = VehicleWheelFinder.BodyBounds(root, wheels, out bool any);
            float lowest = any ? b.min.y : 0f, height = any ? b.size.y : 1.5f;
            float front = float.MinValue, rear = float.MaxValue;
            foreach (var w in wheels) { front = Mathf.Max(front, w.centre.z); rear = Mathf.Min(rear, w.centre.z); }
            float mid = (front + rear) * 0.5f, half = (front - rear) * 0.5f;
            float sign = o.forwardIsMinusZ ? -1f : 1f;
            // The wheels' own lowest point counts as the ground.
            float ground = float.MaxValue;
            foreach (var w in wheels) ground = Mathf.Min(ground, w.centre.y - w.radius);
            return new Vector3(0f, Mathf.Min(lowest, ground) + height * p.comHeight, mid + sign * half * p.comForward);
        }

        static void BuildWheelColliders(GameObject root, VehicleSetupOptions o, VehiclePreset p, List<WheelCandidate> wheels)
        {
            if (root.GetComponentsInChildren<WheelCollider>(true).Length >= 2) return;
            var rb = root.GetComponent<Rigidbody>();
            if (rb != null)
            {
                rb.centerOfMass = CentreOfMass(root, o, p, wheels);
                rb.automaticCenterOfMass = false;
            }
            var controller = GetOrAdd<VehicleController>(root);
            controller.backend = VehicleBackend.WheelColliders;
            controller.wheels.Clear();
            float spring = p.SpringRate(wheels.Count);
            float travel = p.maxRaise + p.maxDrop;
            float mass = rb != null ? rb.mass : p.mass;
            foreach (var w in wheels)
            {
                var anchor = Anchor(root, w, "Wheel " + w.Label, out var visual);
                var wc = Add<WheelCollider>(anchor.gameObject);
                wc.radius = w.radius;
                wc.mass = 20f + w.radius * 60f;
                wc.suspensionDistance = travel;
                wc.center = new Vector3(0f, p.maxRaise, 0f);
                float sprung = mass / wheels.Count;
                wc.suspensionSpring = new JointSpring { spring = spring, damper = 2f * p.dampingRatio * Mathf.Sqrt(spring * sprung), targetPosition = p.maxDrop / travel };
                wc.forwardFriction = Friction(p.forwardGrip);
                wc.sidewaysFriction = Friction(p.sidewaysGrip);
                wc.forceAppPointDistance = 0.1f;
                wc.wheelDampingRate = 0.25f;
                controller.wheels.Add(new VehicleWheelBinding
                {
                    collider = wc, visual = visual, steering = w.front, drive = p.allWheelDrive || !w.front, brake = true, handbrake = !w.front,
                });
            }
        }

        static WheelFrictionCurve Friction(float stiffness) =>
            new WheelFrictionCurve { extremumSlip = 0.4f, extremumValue = 1f, asymptoteSlip = 0.8f, asymptoteValue = 0.5f, stiffness = stiffness };

        static void AddController(GameObject root, VehicleSetupOptions o, VehiclePreset p)
        {
            var c = GetOrAdd<VehicleController>(root);
            c.backend = o.backend;
            c.kind = o.kind;
            c.agesVehicle = root.GetComponent<AgesWheeledVehicle>();
            c.topSpeed = p.topSpeed;
            c.maxSteer = p.maxSteer;
            var wheels = Detected(root, o);
            float radius = 0.4f;
            if (wheels.Count > 0) { radius = 0f; foreach (var w in wheels) radius += w.radius; radius /= wheels.Count; }
            int driven = Mathf.Max(1, p.allWheelDrive ? Mathf.Max(wheels.Count, 4) : Mathf.Max(2, wheels.Count / 2));
            // Torque at the wheels from the engine through first gear (with losses), shared among the driven wheels.
            c.motorTorque = p.engineTorque * p.gears[0] * p.finalDrive * 0.8f / driven * 0.35f;
            c.brakeTorque = p.BrakeTorque(Mathf.Max(wheels.Count, 4), radius);
        }

        static void AddSeats(GameObject root, VehicleSetupOptions o, VehiclePreset p)
        {
            var wheels = Detected(root, o);
            var b = VehicleWheelFinder.BodyBounds(root, wheels, out bool any);
            if (!any) throw new InvalidOperationException("no body to place seats in");
            var seats = GetOrAdd<VehicleSeats>(root);
            seats.controller = root.GetComponent<VehicleController>();
            float sign = o.forwardIsMinusZ ? -1f : 1f;
            float zFront = o.forwardIsMinusZ ? b.min.z : b.max.z, zRear = o.forwardIsMinusZ ? b.max.z : b.min.z;
            float z = Mathf.Lerp(zRear, zFront, p.cabAlong);
            float y = b.min.y + b.size.y * p.seatHeight;
            float x = Mathf.Max(0.3f, b.extents.x * 0.4f);
            float exitX = b.extents.x + 0.6f;
            var holder = new GameObject("Seats").transform;
            holder.SetParent(root.transform, false);
            void Seat(string label, float side, bool driver)
            {
                var seat = new GameObject("Seat " + label).transform;
                seat.SetParent(holder, false);
                seat.localPosition = new Vector3(side * x, y, z);
                seat.localRotation = o.forwardIsMinusZ ? Quaternion.Euler(0f, 180f, 0f) : Quaternion.identity;
                var exit = new GameObject("Exit " + label).transform;
                exit.SetParent(holder, false);
                exit.localPosition = new Vector3(side * exitX, b.min.y + 0.05f, z);
                exit.localRotation = Quaternion.Euler(0f, side * 90f, 0f);
                var exit2 = new GameObject("Exit " + label + " Rear").transform;
                exit2.SetParent(holder, false);
                exit2.localPosition = new Vector3(side * exitX, b.min.y + 0.05f, z - sign * 1.2f);
                var s = new VehicleSeat { label = label, seat = seat, driver = driver };
                s.exits.Add(exit);
                s.exits.Add(exit2);
                seats.seats.Add(s);
            }
            // left-hand drive: the driver sits on the left (negative X)
            Seat("Driver", -1f, true);
            if (p.seats > 1) Seat("Passenger", 1f, false);
        }

        static void AddAttach(GameObject root, VehicleSetupOptions o)
        {
            var wheels = Detected(root, o);
            var b = VehicleWheelFinder.BodyBounds(root, wheels, out bool any);
            if (!any) throw new InvalidOperationException("no body to attach to");
            float zFront = o.forwardIsMinusZ ? b.min.z : b.max.z, zRear = o.forwardIsMinusZ ? b.max.z : b.min.z;
            float sign = o.forwardIsMinusZ ? -1f : 1f;
            float ground = float.MaxValue;
            foreach (var w in wheels) ground = Mathf.Min(ground, w.centre.y - w.radius);
            float lowY = Mathf.Max(b.min.y, ground) + Mathf.Max(0.35f, b.size.y * 0.18f);
            var holder = new GameObject("Attach Points").transform;
            holder.SetParent(root.transform, false);
            var rotFront = o.forwardIsMinusZ ? Quaternion.Euler(0f, 180f, 0f) : Quaternion.identity;
            var rotRear = o.forwardIsMinusZ ? Quaternion.identity : Quaternion.Euler(0f, 180f, 0f);
            VehicleAttachPoint Point(string name, AttachKind kind, Vector3 pos, Quaternion rot, float kN)
            {
                var go = new GameObject(name);
                go.transform.SetParent(holder, false);
                go.transform.SetLocalPositionAndRotation(pos, rot);
                var p = Add<VehicleAttachPoint>(go);
                p.kind = kind; p.maxLoad = kN; p.body = root.GetComponent<Rigidbody>();
                return p;
            }
            var hitch = Point("Tow Hitch", AttachKind.TowHitch, new Vector3(0f, lowY, zRear - sign * 0.15f), rotRear, 60f);
            float eyeX = Mathf.Max(0.25f, b.extents.x * 0.45f);
            Point("Tow Eye L", AttachKind.TowEye, new Vector3(-eyeX, lowY, zFront + sign * 0.1f), rotFront, 40f);
            Point("Tow Eye R", AttachKind.TowEye, new Vector3(eyeX, lowY, zFront + sign * 0.1f), rotFront, 40f);
            var drum = Point("Winch Drum", AttachKind.WinchDrum, new Vector3(0f, lowY + 0.1f, zFront + sign * 0.2f), rotFront, 45f);
            var tow = GetOrAdd<VehicleTow>(root);
            tow.hitch = hitch;
            var winch = GetOrAdd<VehicleWinch>(root);
            winch.drum = drum;
        }

        // ---- boom ------------------------------------------------------------------------------------------------

        static readonly string[] s_Turret = { "turret", "rotator", "slew", "swivel", "pedestal", "boomBase", "boom_base", "boom base" };
        static readonly string[] s_Lower = { "lowerboom", "lower_boom", "lower boom", "boom1", "boom_1", "boom 1", "boomlower", "mainboom", "main_boom", "arm1", "arm_1", "boom_a" };
        static readonly string[] s_Upper = { "upperboom", "upper_boom", "upper boom", "boom2", "boom_2", "boom 2", "boomupper", "jib", "arm2", "arm_2", "boom_b", "fly" };
        static readonly string[] s_Basket = { "bucket", "basket", "platform", "cage", "gondola" };
        static readonly string[] s_Leg = { "outrigger", "stabiliz", "stabilis", "jack", "leg_" };

        static Transform FindByWords(Transform root, string[] words, Func<Transform, bool> accept = null)
        {
            Transform best = null;
            int bestDepth = int.MaxValue;
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
            {
                if (t == root) continue;
                string n = t.name.ToLowerInvariant();
                bool hit = false;
                foreach (var w in words) if (n.Contains(w.ToLowerInvariant())) { hit = true; break; }
                if (!hit || accept != null && !accept(t)) continue;
                int depth = 0;
                for (var p = t; p != root && p != null; p = p.parent) depth++;
                if (depth < bestDepth) { bestDepth = depth; best = t; }
            }
            return best;
        }

        static void AddBoom(GameObject root, VehicleSetupOptions o)
        {
            var boom = GetOrAdd<BucketBoom>(root);
            if (!boom.HasParts)
            {
                boom.basket = boom.basket != null ? boom.basket : FindByWords(root.transform, s_Basket);
                boom.lowerBoom = boom.lowerBoom != null ? boom.lowerBoom : FindByWords(root.transform, s_Lower);
                boom.upperBoom = boom.upperBoom != null ? boom.upperBoom : FindByWords(root.transform, s_Upper);
                boom.turret = boom.turret != null ? boom.turret : FindByWords(root.transform, s_Turret);
                if (!boom.HasParts && boom.turret == null && boom.lowerBoom != null) boom.turret = boom.lowerBoom.parent != root.transform ? boom.lowerBoom.parent : boom.lowerBoom;
                if (!boom.HasParts) throw new InvalidOperationException(
                    "boom parts not found. Name them turret, lower boom, upper boom and basket (or bucket), or assign them on the Bucket Boom component.");
            }
            boom.outriggers.Clear();
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
            {
                string n = t.name.ToLowerInvariant();
                foreach (var w in s_Leg) if (n.Contains(w)) { boom.outriggers.Add(new Outrigger { leg = t, deployOffset = new Vector3(0f, -0.35f, 0f) }); break; }
            }
            boom.Calibrate();
            AddBasketSeat(root, boom);
        }

        static void AddBasketSeat(GameObject root, BucketBoom boom)
        {
            var seats = GetOrAdd<VehicleSeats>(root);
            foreach (var s in seats.seats) if (s.controlsBoom) return;
            var spot = new GameObject("Basket Seat").transform;
            spot.SetParent(boom.basket, false);
            spot.localPosition = Vector3.zero;
            var exit = new GameObject("Basket Exit").transform;
            exit.SetParent(root.transform, false);
            // The exit is on the ground beside the truck, under the folded basket.
            exit.position = new Vector3(boom.basket.position.x, root.transform.position.y, boom.basket.position.z) + root.transform.right * 1.2f;
            var seat = new VehicleSeat { label = "Basket", seat = spot, controlsBoom = true, standing = true };
            seat.exits.Add(exit);
            seats.seats.Add(seat);
        }
    }
}

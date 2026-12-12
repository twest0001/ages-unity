// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>
    /// Ready-made vehicles from primitives: a rear-wheel-drive sedan, a six-wheel
    /// all-wheel-drive truck and a thruster/aerofoil glider. Setup assets are created
    /// in memory unless <paramref name="persist"/> saves them (it may return an
    /// existing asset of that name instead).
    /// </summary>
    public static class VehicleRigs
    {
        public delegate ScriptableObject Persist(ScriptableObject asset, string name);

        static T Keep<T>(T asset, string name, Persist persist) where T : ScriptableObject
        {
            asset.name = name;
            return persist == null ? asset : (T)persist(asset, name);
        }

        static T New<T>(string name, Persist persist, Action<T> fill) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            fill(asset);
            return Keep(asset, name, persist);
        }

        static AnimationCurve Curve(params (float x, float y)[] points)
        {
            var keys = new Keyframe[points.Length];
            for (int i = 0; i < keys.Length; i++) keys[i] = new Keyframe(points[i].x, points[i].y);
            for (int i = 0; i + 1 < keys.Length; i++)
            {
                float slope = (points[i + 1].y - points[i].y) / (points[i + 1].x - points[i].x);
                keys[i].outTangent = slope;
                keys[i + 1].inTangent = slope;
            }
            return new AnimationCurve(keys);
        }

        // -- sedan ------------------------------------------------------------------

        public static AgesWheeledVehicle Sedan(Vector3 position, Quaternion rotation, Color color, Persist persist = null, string name = "Sedan")
        {
            var engine = New<EngineSetupAsset>("Sedan Engine", persist, e =>
            {
                e.maxTorque = 320; e.maxRpm = 6000; e.idleRpm = 900;
                e.torqueCurve = Curve((0, 200), (1000, 260), (2500, 320), (4500, 310), (6000, 250));
            });
            var gearbox = New<TransmissionSetupAsset>("Sedan Gearbox", persist, t =>
            {
                t.forwardRatios = new[] { 3.5f, 2.1f, 1.4f, 1.05f, 0.8f };
                t.reverseRatios = new[] { 3.4f };
                t.finalDriveRatio = 3.5f; t.changeUpRpm = 5200; t.changeDownRpm = 2200; t.gearChangeTime = 0.3f;
            });
            var steering = New<SteeringSetupAsset>("Sedan Steering", persist, s => s.type = SteeringType.Ackermann);
            var front = New<WheelSetupAsset>("Sedan Front Wheel", persist, w =>
            {
                w.radius = 0.33f; w.width = 0.22f; w.flags = WheelFlags.Steering | WheelFlags.Brake | WheelFlags.Abs;
                w.springRate = 37000; w.maxRaise = 0.1f; w.maxDrop = 0.12f; w.maxSteerAngle = 36; w.maxBrakeTorque = 2200;
            });
            var rear = New<WheelSetupAsset>("Sedan Rear Wheel", persist, w =>
            {
                w.radius = 0.33f; w.width = 0.24f;
                w.flags = WheelFlags.Brake | WheelFlags.Handbrake | WheelFlags.Engine | WheelFlags.Abs | WheelFlags.TractionControl;
                w.springRate = 35000; w.maxRaise = 0.1f; w.maxDrop = 0.12f; w.maxBrakeTorque = 1600; w.maxHandbrakeTorque = 3000;
            });
            var setup = New<VehicleSetupAsset>("Sedan Setup", persist, v =>
            {
                v.engine = engine; v.transmission = gearbox; v.steering = steering;
                v.differential = Differential.RearWheelDrive; v.dragArea = 2.2f;
            });

            var (car, vehicle) = Chassis(name, position, rotation, 1500, setup, new Vector3(0, 0.12f, 0.05f));
            var paint = VehicleBuild.Paint(color, 0.7f);
            var dark = VehicleBuild.Paint(new Color(0.08f, 0.09f, 0.1f), 0.85f);
            Body(car, "Body", new Vector3(0, 0.27f, 0), new Vector3(1.72f, 0.46f, 4.3f), paint);
            Body(car, "Cabin", new Vector3(0, 0.7f, -0.25f), new Vector3(1.5f, 0.42f, 2.0f), dark, false);
            Body(car, "Roof", new Vector3(0, 0.94f, -0.3f), new Vector3(1.52f, 0.07f, 1.6f), paint, false);
            Lights(car, 2.16f, 0.72f, 0.3f);
            Wheels(car, front, rear: rear, track: 1.62f, axles: new[] { 1.35f, -1.35f }, frontAxles: 1);
            return vehicle;
        }

        // -- truck --------------------------------------------------------------------

        public static AgesWheeledVehicle Truck(Vector3 position, Quaternion rotation, Color color, Persist persist = null, string name = "Truck 6x6")
        {
            var engine = New<EngineSetupAsset>("Truck Engine", persist, e =>
            {
                e.maxTorque = 900; e.maxRpm = 3200; e.idleRpm = 700;
                e.torqueCurve = Curve((0, 600), (700, 700), (1400, 900), (2200, 860), (3200, 640));
            });
            var gearbox = New<TransmissionSetupAsset>("Truck Gearbox", persist, t =>
            {
                t.forwardRatios = new[] { 5.2f, 3.1f, 2.0f, 1.4f, 1.0f };
                t.reverseRatios = new[] { 4.8f };
                t.finalDriveRatio = 4.4f; t.changeUpRpm = 2700; t.changeDownRpm = 1300; t.gearChangeTime = 0.5f;
            });
            var front = New<WheelSetupAsset>("Truck Front Wheel", persist, w =>
            {
                w.radius = 0.52f; w.width = 0.36f; w.mass = 60;
                w.flags = WheelFlags.Steering | WheelFlags.Brake | WheelFlags.Engine | WheelFlags.Abs;
                w.springRate = 95000; w.maxRaise = 0.14f; w.maxDrop = 0.18f; w.maxSteerAngle = 34;
                w.maxBrakeTorque = 5000; w.corneringStiffness = 220000;
            });
            var rear = New<WheelSetupAsset>("Truck Rear Wheel", persist, w =>
            {
                w.radius = 0.52f; w.width = 0.36f; w.mass = 60;
                w.flags = WheelFlags.Brake | WheelFlags.Handbrake | WheelFlags.Engine | WheelFlags.Abs;
                w.springRate = 90000; w.maxRaise = 0.14f; w.maxDrop = 0.18f;
                w.maxBrakeTorque = 5000; w.maxHandbrakeTorque = 7000; w.corneringStiffness = 220000;
            });
            var setup = New<VehicleSetupAsset>("Truck Setup", persist, v =>
            {
                v.engine = engine; v.transmission = gearbox;
                v.differential = Differential.AllWheelDrive; v.frontRearSplit = 0.6f;
                v.dragArea = 6f; v.dragCoefficient = 0.6f;
            });

            var (truck, vehicle) = Chassis(name, position, rotation, 4500, setup, new Vector3(0, 0.15f, 0.2f));
            var paint = VehicleBuild.Paint(color, 0.5f);
            var steel = VehicleBuild.Paint(new Color(0.35f, 0.36f, 0.38f), 0.4f);
            var dark = VehicleBuild.Paint(new Color(0.08f, 0.09f, 0.1f), 0.85f);
            Body(truck, "Frame", new Vector3(0, 0.42f, 0), new Vector3(2.2f, 0.35f, 6.4f), steel);
            Body(truck, "Cab", new Vector3(0, 1.33f, 2.15f), new Vector3(2.3f, 1.45f, 1.9f), paint);
            Body(truck, "Windscreen", new Vector3(0, 1.55f, 3.12f), new Vector3(2.0f, 0.6f, 0.05f), dark, false);
            Body(truck, "Bed", new Vector3(0, 1.05f, -1.15f), new Vector3(2.36f, 0.9f, 4.0f), paint, false);
            Lights(truck, 3.2f, 0.95f, 0.5f);
            Wheels(truck, front, rear: rear, track: 2.2f, axles: new[] { 2.3f, -1.05f, -2.4f }, frontAxles: 1);
            return vehicle;
        }

        // -- glider ---------------------------------------------------------------------

        public static AgesWheeledVehicle Glider(Vector3 position, Quaternion rotation, Color color, Persist persist = null, string name = "Glider")
        {
            var nose = New<WheelSetupAsset>("Glider Nose Wheel", persist, w =>
            {
                w.radius = 0.25f; w.width = 0.12f; w.mass = 8; w.flags = WheelFlags.Steering | WheelFlags.Brake;
                w.springRate = 22000; w.maxRaise = 0.1f; w.maxDrop = 0.15f; w.maxSteerAngle = 25; w.maxBrakeTorque = 400;
            });
            var main = New<WheelSetupAsset>("Glider Main Wheel", persist, w =>
            {
                w.radius = 0.28f; w.width = 0.14f; w.mass = 10; w.flags = WheelFlags.Brake | WheelFlags.Handbrake;
                w.springRate = 30000; w.maxRaise = 0.1f; w.maxDrop = 0.15f; w.maxBrakeTorque = 700; w.maxHandbrakeTorque = 900;
            });
            var setup = New<VehicleSetupAsset>("Glider Setup", persist, v =>
            {
                v.differential = Differential.FromWheelFlags; // nothing driven: the thruster pushes
                v.dragArea = 1.2f; v.downforceCoefficient = 0; v.flags = VehicleFlags.DisableSleep;
                v.aerofoils.Add(Foil(ControlSurface.Wing, new Vector3(-2.6f, 0.5f, -0.15f), Vector3.up, 7, 6, 8));
                v.aerofoils.Add(Foil(ControlSurface.Wing, new Vector3(2.6f, 0.5f, -0.15f), Vector3.up, 7, 6, 8));
                v.aerofoils.Add(Foil(ControlSurface.Elevator, new Vector3(0, 0.55f, -2.9f), Vector3.up, 2.2f, 0, 14));
                v.aerofoils.Add(Foil(ControlSurface.Rudder, new Vector3(0, 1.05f, -2.9f), Vector3.right, 1.2f, 0, 18));
                v.thrusters.Add(new ThrusterSetup { type = ThrusterType.Fixed, offset = new Vector3(0, 0, -2.4f), axis = Vector3.forward, maxThrustForce = 6500 });
            });

            var (glider, vehicle) = Chassis(name, position, rotation, 850, setup, new Vector3(0, 0.25f, 0.05f));
            var paint = VehicleBuild.Paint(color, 0.7f);
            var white = VehicleBuild.Paint(new Color(0.92f, 0.93f, 0.95f), 0.7f);
            var dark = VehicleBuild.Paint(new Color(0.08f, 0.09f, 0.1f), 0.85f);
            Body(glider, "Fuselage", new Vector3(0, 0.35f, -0.35f), new Vector3(0.8f, 0.65f, 4.8f), paint);
            Body(glider, "Canopy", new Vector3(0, 0.75f, 0.7f), new Vector3(0.65f, 0.25f, 1.2f), dark, false);
            Body(glider, "Wing", new Vector3(0, 0.55f, -0.15f), new Vector3(7.6f, 0.07f, 1.25f), white, false);
            Body(glider, "Tailplane", new Vector3(0, 0.55f, -2.65f), new Vector3(2.6f, 0.05f, 0.65f), white, false);
            Body(glider, "Fin", new Vector3(0, 1.05f, -2.65f), new Vector3(0.05f, 0.95f, 0.65f), paint, false);
            Wheel(glider, "Wheel N", new Vector3(0, -0.2f, 1.6f), nose, AxleMode.Front);
            Wheel(glider, "Wheel L", new Vector3(-0.85f, -0.2f, -0.45f), main, AxleMode.Rear);
            Wheel(glider, "Wheel R", new Vector3(0.85f, -0.2f, -0.45f), main, AxleMode.Rear);
            return vehicle;
        }

        static AerofoilSetup Foil(ControlSurface type, Vector3 offset, Vector3 up, float area, float camber, float control)
        {
            var f = AerofoilSetup.Default;
            f.type = type; f.offset = offset; f.upAxis = up; f.area = area; f.camber = camber; f.maxControlAngle = control;
            return f;
        }

        // -- parts ----------------------------------------------------------------------

        static (GameObject, AgesWheeledVehicle) Chassis(string name, Vector3 position, Quaternion rotation, float mass,
            VehicleSetupAsset setup, Vector3 centreOfMass)
        {
            var go = new GameObject(name);
            go.SetActive(false); // configure before OnEnable
            go.transform.SetPositionAndRotation(position, rotation);
            var rb = go.AddComponent<Rigidbody>();
            rb.mass = mass;
            rb.interpolation = RigidbodyInterpolation.Interpolate;
            rb.collisionDetectionMode = CollisionDetectionMode.ContinuousDynamic;
            rb.linearDamping = 0;
            rb.angularDamping = 0.05f;
            var vehicle = go.AddComponent<AgesWheeledVehicle>();
            vehicle.setup = setup;
            vehicle.overrideCentreOfMass = true;
            vehicle.centreOfMass = centreOfMass;
            return (go, vehicle);
        }

        /// <summary>Activates a vehicle built by this class (Play mode then registers it).</summary>
        public static AgesWheeledVehicle Activate(this AgesWheeledVehicle vehicle)
        {
            vehicle.gameObject.SetActive(true);
            return vehicle;
        }

        static void Body(GameObject root, string name, Vector3 position, Vector3 size, Material material, bool collider = true) =>
            VehicleBuild.Box(name, root.transform, position, Quaternion.identity, size, material, collider);

        static void Lights(GameObject root, float front, float halfWidth, float height)
        {
            var white = VehicleBuild.Paint(new Color(1f, 0.97f, 0.8f), 0.9f);
            var red = VehicleBuild.Paint(new Color(0.85f, 0.05f, 0.05f), 0.9f);
            foreach (float side in new[] { -1f, 1f })
            {
                Body(root, "Headlight", new Vector3(side * halfWidth * 0.85f, height, front), new Vector3(0.32f, 0.12f, 0.04f), white, false);
                Body(root, "Tail light", new Vector3(side * halfWidth * 0.85f, height, -front), new Vector3(0.32f, 0.12f, 0.04f), red, false);
            }
        }

        static void Wheels(GameObject root, WheelSetupAsset front, WheelSetupAsset rear, float track, float[] axles, int frontAxles)
        {
            for (int a = 0; a < axles.Length; a++)
                foreach (float side in new[] { -1f, 1f })
                    Wheel(root, $"Wheel {(a < frontAxles ? "F" : "R")}{(side < 0 ? "L" : "R")}{(axles.Length > 2 && a >= frontAxles ? a.ToString() : "")}",
                        new Vector3(side * track * 0.5f, 0, axles[a]), a < frontAxles ? front : rear, a < frontAxles ? AxleMode.Front : AxleMode.Rear);
        }

        /// <summary>Adds a wheel with a visual cylinder and a spoke (so spin shows) at a local position.</summary>
        public static AgesVehicleWheel Wheel(GameObject root, string name, Vector3 localPosition, WheelSetupAsset setup, AxleMode axle)
        {
            var go = new GameObject(name);
            go.transform.SetParent(root.transform, false);
            go.transform.localPosition = localPosition;
            var wheel = go.AddComponent<AgesVehicleWheel>();
            wheel.setup = setup;
            wheel.axle = axle;
            var tyre = VehicleBuild.Paint(new Color(0.06f, 0.06f, 0.065f), 0.15f);
            var rim = VehicleBuild.Paint(new Color(0.75f, 0.76f, 0.78f), 0.8f);
            float d = setup.radius * 2, w = setup.width;
            var flat = Quaternion.Euler(0, 0, 90);
            VehicleBuild.Shape(PrimitiveType.Cylinder, "Tyre", go.transform, Vector3.zero, flat, new Vector3(d, w * 0.5f, d), tyre, false);
            VehicleBuild.Shape(PrimitiveType.Cylinder, "Rim", go.transform, Vector3.zero, flat, new Vector3(d * 0.62f, w * 0.52f, d * 0.62f), rim, false);
            VehicleBuild.Box("Spoke", go.transform, Vector3.zero, Quaternion.identity, new Vector3(w * 1.08f, d * 0.6f, d * 0.09f), tyre, false);
            VehicleBuild.Box("Spoke", go.transform, Vector3.zero, Quaternion.identity, new Vector3(w * 1.08f, d * 0.09f, d * 0.6f), tyre, false);
            return wheel;
        }
    }
}

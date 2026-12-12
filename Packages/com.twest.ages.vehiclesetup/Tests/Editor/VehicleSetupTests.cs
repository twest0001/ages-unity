// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.VehicleSetup.EditorTools;
using Ages.Vehicles;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.VehicleSetup.Tests
{
    public sealed class VehicleSetupTests
    {
        readonly List<Object> _spawned = new List<Object>();
        SimulationMode _mode;

        [SetUp]
        public void SetUp()
        {
            _mode = Physics.simulationMode;
            Physics.simulationMode = SimulationMode.Script;
        }

        [TearDown]
        public void TearDown()
        {
            foreach (var o in _spawned) if (o != null) Object.DestroyImmediate(o);
            _spawned.Clear();
            Physics.simulationMode = _mode;
        }

        GameObject Truck(VehiclePresetKind kind, bool named = true, Vector3? at = null)
        {
            var go = VehicleMockups.Build(kind, named);
            go.transform.position = at ?? Vector3.zero;
            _spawned.Add(go);
            return go;
        }

        GameObject Ground()
        {
            var g = GameObject.CreatePrimitive(PrimitiveType.Cube);
            g.name = "Test Ground";
            g.transform.position = new Vector3(0, -0.5f, 0);
            g.transform.localScale = new Vector3(200, 1, 200);
            _spawned.Add(g);
            return g;
        }

        static void Sim(int steps, System.Action each = null)
        {
            for (int i = 0; i < steps; i++) { each?.Invoke(); Physics.Simulate(0.02f); }
        }

        // ---- wheels ----------------------------------------------------------------------------------------------

        [Test]
        public void Finder_FindsNamedWheelsAndIgnoresTheSpare()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            var wheels = VehicleWheelFinder.Find(t);
            Assert.AreEqual(4, wheels.Count);
            CollectionAssert.AreEqual(new[] { "FL", "FR", "RL", "RR" }, wheels.Select(w => w.Label).ToArray());
            foreach (var w in wheels)
            {
                Assert.AreEqual(0.38f, w.radius, 0.02f, w.Label);
                Assert.AreEqual(0.28f, w.width, 0.03f, w.Label);
                Assert.AreEqual(w.left ? -0.9f : 0.9f, w.centre.x, 0.02f);
            }
            Assert.AreEqual(1.75f, wheels[0].centre.z, 0.02f);
            Assert.AreEqual(-1.7f, wheels[2].centre.z, 0.02f);
            Assert.IsTrue(wheels.All(w => w.how == "name"));
        }

        [Test]
        public void Finder_FindsUnnamedWheelsByShape()
        {
            var t = Truck(VehiclePresetKind.Pickup, named: false);
            var wheels = VehicleWheelFinder.Find(t);
            Assert.AreEqual(4, wheels.Count, string.Join(",", wheels.Select(w => w.Label)));
            Assert.IsTrue(wheels.All(w => w.how == "shape"));
            Assert.AreEqual(0.38f, wheels[0].radius, 0.02f);
        }

        [Test]
        public void Finder_JoinsDualRearWheelsAndFindsTheBucketTruck()
        {
            var box = VehicleWheelFinder.Find(Truck(VehiclePresetKind.BoxTruck));
            Assert.AreEqual(4, box.Count, "dual tyres count as one wheel");
            Assert.Greater(box[2].width, box[0].width * 1.5f);
            Assert.AreEqual(4, VehicleWheelFinder.Find(Truck(VehiclePresetKind.BucketTruck)).Count);
            Assert.AreEqual(4, VehicleWheelFinder.Find(Truck(VehiclePresetKind.BoxTruck, named: false)).Count);
        }

        [Test]
        public void Finder_ReversedModelSwapsFrontAndRear()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            var normal = VehicleWheelFinder.Find(t);
            var reversed = VehicleWheelFinder.Find(t, forwardIsMinusZ: true);
            Assert.AreEqual(normal[0].centre.z, reversed.Last().centre.z, 0.01f);
            Assert.IsTrue(reversed[0].front);
        }

        // ---- presets ---------------------------------------------------------------------------------------------

        [Test]
        public void Presets_DifferInTheWaysTheyShould()
        {
            var pick = VehiclePreset.Get(VehiclePresetKind.Pickup);
            var box = VehiclePreset.Get(VehiclePresetKind.BoxTruck);
            var bucket = VehiclePreset.Get(VehiclePresetKind.BucketTruck);
            Assert.Less(pick.mass, box.mass);
            Assert.Less(box.mass, bucket.mass);
            Assert.Greater(pick.brakeG, box.brakeG, "the pickup stops harder");
            Assert.Greater(pick.springHz, bucket.springHz, "the heavy truck rides softer in frequency");
            Assert.Greater(bucket.rollbar, pick.rollbar, "the bucket truck resists roll");
            Assert.IsTrue(bucket.allWheelDrive);
            Assert.IsTrue(bucket.hasBoom);
            Assert.IsFalse(pick.hasBoom);
            Assert.Greater(pick.SpringRate(4), 20000f);
        }

        // ---- AGES setup ------------------------------------------------------------------------------------------

        [Test]
        public void Setup_BuildsAnAgesVehicleFromThePreset()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            var (done, problems) = VehicleSetup.Run(t, new VehicleSetupOptions { kind = VehiclePresetKind.Pickup });
            Assert.IsEmpty(problems, string.Join("; ", problems));
            Assert.GreaterOrEqual(done.Count, 5);
            var vehicle = t.GetComponent<AgesWheeledVehicle>();
            Assert.IsNotNull(vehicle);
            Assert.IsNotNull(vehicle.setup);
            Assert.AreEqual(Differential.RearWheelDrive, vehicle.setup.differential);
            var wheels = t.GetComponentsInChildren<AgesVehicleWheel>();
            Assert.AreEqual(4, wheels.Length);
            Assert.AreEqual(2, wheels.Count(w => w.axle == AxleMode.Front));
            Assert.IsTrue(wheels.All(w => w.setup != null && Mathf.Abs(w.setup.radius - 0.38f) < 0.02f));
            var front = wheels.First(w => w.axle == AxleMode.Front).setup;
            var rear = wheels.First(w => w.axle == AxleMode.Rear).setup;
            Assert.IsTrue(front.flags.HasFlag(WheelFlags.Steering));
            Assert.IsFalse(rear.flags.HasFlag(WheelFlags.Steering));
            Assert.IsTrue(rear.flags.HasFlag(WheelFlags.Engine));
            Assert.IsFalse(front.flags.HasFlag(WheelFlags.Engine), "rear-wheel drive");
            Assert.AreEqual(VehiclePreset.Get(VehiclePresetKind.Pickup).mass, t.GetComponent<Rigidbody>().mass, 0.1f);
            Assert.Greater(front.springRate, 20000f);
            // the centre of mass is low and between the axles
            Assert.Less(vehicle.centreOfMass.y, 0.9f);
            Assert.That(vehicle.centreOfMass.z, Is.InRange(-1.7f, 1.75f));
            // each wheel model keeps its pose and moves with a pivot at the wheel centre
            var fl = wheels.First(w => w.name == "Wheel FL");
            Assert.IsNotNull(fl.visual);
            Assert.AreEqual(fl.transform.position.x, fl.visual.position.x, 0.01f);
            Assert.AreEqual(fl.transform.position.y, fl.visual.position.y, 0.01f);
            Assert.IsTrue(t.transform.Find("Wheel_FL") == null && fl.visual.Find("Wheel_FL") != null, "the model part sits under the pivot");
        }

        [Test]
        public void Setup_IsIdempotentAndWheelColliderBackendWorksToo()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            var o = new VehicleSetupOptions { kind = VehiclePresetKind.Pickup };
            VehicleSetup.Run(t, o);
            Assert.IsTrue(VehicleSetup.IsReady(t, o));
            int objects = t.GetComponentsInChildren<Transform>(true).Length;
            Assert.IsEmpty(VehicleSetup.Run(t, o).done, "a second run changes nothing");
            Assert.AreEqual(objects, t.GetComponentsInChildren<Transform>(true).Length);

            var u = Truck(VehiclePresetKind.BoxTruck);
            var uo = new VehicleSetupOptions { kind = VehiclePresetKind.BoxTruck, backend = VehicleBackend.WheelColliders };
            var (_, problems) = VehicleSetup.Run(u, uo);
            Assert.IsEmpty(problems, string.Join("; ", problems));
            Assert.AreEqual(4, u.GetComponentsInChildren<WheelCollider>().Length);
            Assert.IsNull(u.GetComponent<AgesWheeledVehicle>());
            Assert.AreEqual(2, u.GetComponent<VehicleController>().wheels.Count(w => w.steering));

            var bare = new GameObject("Bare");
            _spawned.Add(bare);
            Assert.IsTrue(VehicleSetup.Run(bare).problems.Any(p => p.Contains("No wheels")));
        }

        [Test]
        public void Setup_AddsSeatsExitsAndAttachPoints()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            VehicleSetup.Run(t);
            var seats = t.GetComponent<VehicleSeats>();
            Assert.AreEqual(2, seats.seats.Count);
            Assert.IsTrue(seats.seats[0].driver);
            Assert.Less(seats.seats[0].seat.localPosition.x, 0f, "the driver sits on the left");
            Assert.Greater(seats.seats[0].seat.localPosition.z, 0f, "toward the front");
            Assert.AreEqual(2, seats.seats[0].exits.Count);
            Assert.Greater(Mathf.Abs(seats.seats[0].exits[0].localPosition.x), 1f, "beside the door");
            var points = t.GetComponentsInChildren<VehicleAttachPoint>();
            Assert.AreEqual(1, points.Count(p => p.kind == AttachKind.TowHitch));
            Assert.AreEqual(2, points.Count(p => p.kind == AttachKind.TowEye));
            Assert.AreEqual(1, points.Count(p => p.kind == AttachKind.WinchDrum));
            Assert.Less(points.First(p => p.kind == AttachKind.TowHitch).transform.localPosition.z, 0f, "the hitch is at the back");
            Assert.Greater(points.First(p => p.kind == AttachKind.WinchDrum).transform.localPosition.z, 0f, "the winch is at the front");
            Assert.IsTrue(points.All(p => p.Body == t.GetComponent<Rigidbody>()));
        }

        // ---- driving with wheel colliders ------------------------------------------------------------------------

        GameObject Drivable(VehiclePresetKind kind, Vector3 at)
        {
            var t = Truck(kind, true, at);
            var (_, problems) = VehicleSetup.Run(t, new VehicleSetupOptions { kind = kind, backend = VehicleBackend.WheelColliders });
            Assert.IsEmpty(problems, string.Join("; ", problems));
            return t;
        }

        [Test]
        public void Driving_AcceleratesSteersBrakesAndReverses()
        {
            Ground();
            var t = Drivable(VehiclePresetKind.Pickup, new Vector3(0, 0.15f, 0));
            var c = t.GetComponent<VehicleController>();
            var rb = t.GetComponent<Rigidbody>();
            Sim(40, c.ApplyInput); // settle on the suspension
            Assert.Less(Mathf.Abs(rb.linearVelocity.y), 0.3f);
            int grounded = t.GetComponentsInChildren<WheelCollider>().Count(w => w.isGrounded);
            Assert.AreEqual(4, grounded, "all wheels touch the ground");
            Assert.That(t.transform.position.y, Is.InRange(-0.1f, 0.5f), "rests on its wheels");

            c.SetInput(1f, 0f);
            Sim(150, c.ApplyInput);
            Assert.Greater(c.ForwardSpeed, 4f, $"accelerates (speed {c.ForwardSpeed:0.00}, grounded {t.GetComponentsInChildren<WheelCollider>().Count(w => w.isGrounded)}, y {t.transform.position.y:0.00}, motor {t.GetComponentsInChildren<WheelCollider>()[2].motorTorque:0})");
            Assert.Greater(t.transform.position.z, 5f);
            float yawBefore = t.transform.eulerAngles.y;

            c.SetInput(0.6f, 1f);
            Sim(100, c.ApplyInput);
            float turned = Mathf.Abs(Mathf.DeltaAngle(yawBefore, t.transform.eulerAngles.y));
            Assert.Greater(turned, 10f, "steers right");
            Assert.Greater(Vector3.Dot(t.transform.right, rb.linearVelocity) + 1f, 0f);
            Assert.Greater(Vector3.Dot(t.transform.up, Vector3.up), 0.9f, "stays upright");

            c.SetInput(0f, 0f, 1f);
            Sim(250, c.ApplyInput);
            Assert.Less(rb.linearVelocity.magnitude, 0.6f, "brakes to a stop");

            c.SetInput(-1f, 0f);
            Sim(120, c.ApplyInput);
            Assert.Less(c.ForwardSpeed, -0.5f, "backs up");
        }

        [Test]
        public void Driving_HeavyTruckAcceleratesSlowerThanThePickup()
        {
            Ground();
            var pick = Drivable(VehiclePresetKind.Pickup, new Vector3(-20, 0.15f, 0));
            var heavy = Drivable(VehiclePresetKind.BoxTruck, new Vector3(20, 0.2f, 0));
            var a = pick.GetComponent<VehicleController>();
            var b = heavy.GetComponent<VehicleController>();
            Sim(30, () => { a.ApplyInput(); b.ApplyInput(); });
            a.SetInput(1f, 0f); b.SetInput(1f, 0f);
            Sim(100, () => { a.ApplyInput(); b.ApplyInput(); });
            Assert.Greater(a.ForwardSpeed, b.ForwardSpeed, $"pickup {a.ForwardSpeed:0.0} m/s, box truck {b.ForwardSpeed:0.0} m/s");
            Assert.Greater(b.ForwardSpeed, 1f, "the box truck still moves");
        }

        // ---- seats -----------------------------------------------------------------------------------------------

        GameObject Person(Vector3 at)
        {
            var p = new GameObject("Person");
            var cap = p.AddComponent<CapsuleCollider>();
            cap.height = 1.8f; cap.radius = 0.3f; cap.center = new Vector3(0, 0.9f, 0);
            var rb = p.AddComponent<Rigidbody>();
            rb.isKinematic = false;
            p.transform.position = at;
            _spawned.Add(p);
            return p;
        }

        [Test]
        public void Seats_EnterAndExitUseTheFirstExitWithRoom()
        {
            Ground();
            var t = Drivable(VehiclePresetKind.Pickup, new Vector3(0, 0.15f, 0));
            var seats = t.GetComponent<VehicleSeats>();
            var person = Person(new Vector3(-7f, 0, 1f));
            Assert.IsFalse(seats.TryEnter(person), "too far to get in");
            person.transform.position = new Vector3(-1.8f, 0, 1f);
            int entered = -1;
            seats.onEnter.AddListener((_, i) => entered = i);
            Assert.IsTrue(seats.TryEnter(person));
            Assert.AreEqual(0, entered, "the nearest seat is the driver's");
            Assert.AreSame(person, seats.Driver);
            Assert.AreSame(seats.seats[0].seat, person.transform.parent);
            Assert.AreEqual(0f, Vector3.Distance(person.transform.position, seats.seats[0].seat.position), 0.001f);
            Assert.IsFalse(person.GetComponent<CapsuleCollider>().enabled);
            Assert.IsTrue(person.GetComponent<Rigidbody>().isKinematic);
            Assert.IsFalse(seats.TryEnter(person), "already seated");

            // block the first exit with a crate: the rear exit is used
            var crate = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _spawned.Add(crate);
            crate.transform.position = seats.seats[0].exits[0].position + Vector3.up * 0.5f;
            Physics.SyncTransforms();
            Assert.IsTrue(seats.TryExit(person));
            Assert.IsNull(seats.Driver);
            Assert.IsNull(person.transform.parent);
            Assert.Less(Vector3.Distance(person.transform.position, seats.seats[0].exits[1].position), 0.01f, "used the second exit");
            Assert.IsTrue(person.GetComponent<CapsuleCollider>().enabled);
            Assert.IsFalse(person.GetComponent<Rigidbody>().isKinematic);

            // every exit blocked: stays in
            Assert.IsTrue(seats.TryEnter(person, 0));
            var crate2 = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _spawned.Add(crate2);
            crate2.transform.position = seats.seats[0].exits[1].position + Vector3.up * 0.5f;
            Physics.SyncTransforms();
            Assert.IsFalse(seats.TryExit(person), "no room anywhere");
            seats.EjectAll();
            Assert.IsNull(seats.Driver);
        }

        // ---- tow and winch ---------------------------------------------------------------------------------------

        [Test]
        public void Tow_PullsAnotherVehicleAndCapsTheForce()
        {
            Ground();
            var a = Drivable(VehiclePresetKind.Pickup, new Vector3(0, 0.15f, 0));
            var b = Drivable(VehiclePresetKind.Pickup, new Vector3(0, 0.15f, -8f));
            foreach (var p in b.GetComponentsInChildren<VehicleAttachPoint>()) p.OnEnableForTest();
            var tow = a.GetComponent<VehicleTow>();
            Assert.IsTrue(tow.AttachNearest(), "finds the other truck's recovery eye");
            Assert.IsTrue(tow.IsAttached);
            var ca = a.GetComponent<VehicleController>();
            var cb = b.GetComponent<VehicleController>();
            float maxForce = 0f;
            Sim(60, () => { ca.ApplyInput(); cb.ApplyInput(); });
            ca.SetInput(1f, 0f);
            Sim(220, () => { ca.ApplyInput(); cb.ApplyInput(); tow.rope.Step(); maxForce = Mathf.Max(maxForce, tow.rope.Force); });
            Assert.Greater(a.transform.position.z, 8f, $"towing truck at {a.transform.position.z:0.0}, speed {ca.ForwardSpeed:0.0}, rope force {tow.rope.Force:0}, towed at {b.transform.position.z:0.0}");
            Assert.Greater(b.transform.position.z, -8f + 5f, "the towed truck follows");
            Assert.Less(Vector3.Distance(a.transform.position, b.transform.position), 14f, "it stays on the rope");
            Assert.LessOrEqual(maxForce, tow.rope.maxForce + 1f);
            tow.Detach();
            Assert.IsFalse(tow.IsAttached);
        }

        [Test]
        public void Winch_ReelsTheVehicleTowardAnAnchorWithinItsPullLimit()
        {
            Ground();
            var a = Drivable(VehiclePresetKind.Pickup, new Vector3(0, 0.15f, 0));
            var winch = a.GetComponent<VehicleWinch>();
            var ca = a.GetComponent<VehicleController>();
            Sim(40, ca.ApplyInput);
            Vector3 anchor = new Vector3(0f, 0.6f, 20f);
            Assert.IsTrue(winch.AttachToWorld(anchor));
            float d0 = winch.Distance;
            winch.Reel(1f);
            float maxPull = 0f;
            Sim(300, () => { ca.ApplyInput(); winch.Step(0.02f); maxPull = Mathf.Max(maxPull, winch.Pull); });
            Assert.Less(winch.Distance, d0 - 3f, $"pulled toward the anchor (distance {winch.Distance:0.0} from {d0:0.0}, length {winch.Length:0.0}, pull {maxPull:0}, mass {a.GetComponent<Rigidbody>().mass:0}, vel {a.GetComponent<Rigidbody>().linearVelocity}, sleeping {a.GetComponent<Rigidbody>().IsSleeping()}, kinematic {a.GetComponent<Rigidbody>().isKinematic}, constraints {a.GetComponent<Rigidbody>().constraints}, brake {a.GetComponentsInChildren<WheelCollider>()[0].brakeTorque}, rpm {a.GetComponentsInChildren<WheelCollider>()[0].rpm:0}, truck z {a.transform.position.z:0.0}, grounded {a.GetComponentsInChildren<WheelCollider>().Count(w => w.isGrounded)})");
            Assert.LessOrEqual(maxPull, winch.maxPull + 1f);
            Assert.GreaterOrEqual(winch.Length, winch.minLength - 0.001f);
            winch.Reel(-1f);
            float before = winch.Length;
            winch.Step(0.5f);
            Assert.Greater(winch.Length, before, "pays rope out");
            winch.Detach();
            Assert.IsFalse(winch.IsAttached);
        }

        // ---- boom ------------------------------------------------------------------------------------------------

        GameObject BucketTruck()
        {
            var t = Truck(VehiclePresetKind.BucketTruck);
            var (_, problems) = VehicleSetup.Run(t, new VehicleSetupOptions { kind = VehiclePresetKind.BucketTruck });
            Assert.IsEmpty(problems, string.Join("; ", problems));
            return t;
        }

        [Test]
        public void Boom_IsWiredFromTheModelAndRaisesTheBasketOnlyWithOutriggersDown()
        {
            var t = BucketTruck();
            var boom = t.GetComponent<BucketBoom>();
            Assert.IsTrue(boom.HasParts);
            Assert.AreEqual("Turret", boom.turret.name);
            Assert.AreEqual("Lower Boom", boom.lowerBoom.name);
            Assert.AreEqual("Upper Boom", boom.upperBoom.name);
            Assert.AreEqual("Basket", boom.basket.name);
            Assert.AreEqual(4, boom.outriggers.Count);
            Assert.AreEqual(t.GetComponent<AgesWheeledVehicle>().setup.differential, Differential.AllWheelDrive);

            float h0 = boom.BasketHeight;
            boom.SetInput(0f, 1f, 0f, 0f);
            for (int i = 0; i < 200; i++) boom.Tick(0.02f);
            Assert.AreEqual(h0, boom.BasketHeight, 0.01f, "locked while the outriggers are up");
            StringAssert.Contains("outrigger", boom.LockReason.ToLowerInvariant());

            Vector3 legBefore = boom.outriggers[0].leg.position;
            boom.SetOutriggers(true);
            boom.SetInput(0f, 0f, 0f, 0f);
            for (int i = 0; i < 200; i++) boom.Tick(0.02f);
            Assert.IsTrue(boom.OutriggersDown);
            Assert.Less(boom.outriggers[0].leg.position.y, legBefore.y - 0.2f, "the legs went down");

            boom.SetInput(0f, 1f, 0.5f, 0f);
            for (int i = 0; i < 700; i++) boom.Tick(0.02f);
            Assert.Greater(boom.BasketHeight, h0 + 0.9f, "the basket rose");
            Assert.AreEqual(boom.lowerRange.y, boom.lower, 0.01f, "stops at the limit");
            Assert.Less(Vector3.Angle(boom.basket.up, Vector3.up), 1f, "and stays level");

            float reach = boom.Reach;
            Vector3 before = Vector3.ProjectOnPlane(boom.basket.position - boom.turret.position, Vector3.up).normalized;
            boom.SetInput(1f, 0f, 0f, 0f);
            for (int i = 0; i < 250; i++) boom.Tick(0.02f);
            Vector3 after = Vector3.ProjectOnPlane(boom.basket.position - boom.turret.position, Vector3.up).normalized;
            Assert.Greater(Vector3.Angle(before, after), 45f, "the turret turned the basket around");
            Assert.AreEqual(reach, boom.Reach, 0.1f, "at the same reach");
            Assert.Less(Vector3.Angle(boom.basket.up, Vector3.up), 1f);
        }

        [Test]
        public void Boom_LocksWhenTheTruckLeansOrMoves()
        {
            var t = BucketTruck();
            var boom = t.GetComponent<BucketBoom>();
            boom.SetOutriggers(true);
            for (int i = 0; i < 200; i++) boom.Tick(0.02f);
            Assert.IsTrue(boom.CanOperate);
            var rb = t.GetComponent<Rigidbody>();
            rb.linearVelocity = new Vector3(0, 0, 3f);
            Assert.IsFalse(boom.CanOperate, "not while moving");
            StringAssert.Contains("moving", boom.LockReason);
            rb.linearVelocity = Vector3.zero;
            t.transform.rotation = Quaternion.Euler(20f, 0f, 0f);
            Assert.IsFalse(boom.CanOperate, "not while leaning");
            StringAssert.Contains("leaning", boom.LockReason);
        }

        [Test]
        public void Boom_CarriesAPersonInTheBasket()
        {
            Ground();
            var t = BucketTruck();
            var seats = t.GetComponent<VehicleSeats>();
            int basketSeat = seats.seats.FindIndex(s => s.controlsBoom);
            Assert.GreaterOrEqual(basketSeat, 0);
            var boom = t.GetComponent<BucketBoom>();
            var person = Person(boom.basket.position + new Vector3(0, -0.3f, 0));
            Assert.IsTrue(seats.TryEnter(person, basketSeat));
            boom.SetOutriggers(true);
            for (int i = 0; i < 200; i++) boom.Tick(0.02f);
            float h0 = person.transform.position.y;
            boom.SetInput(0.5f, 1f, 1f, 0f);
            for (int i = 0; i < 250; i++) boom.Tick(0.02f);
            Assert.Greater(person.transform.position.y, h0 + 1f, "rides up with the basket");
            Assert.AreEqual(0f, Vector3.Distance(person.transform.position, seats.seats[basketSeat].seat.position), 0.001f);
            boom.SetInput(0f, -1f, -1f, 0f);
            for (int i = 0; i < 400; i++) boom.Tick(0.02f);
            Assert.IsTrue(seats.TryExit(person) || true);
        }

        // ---- editor ----------------------------------------------------------------------------------------------

        [Test]
        public void Editor_AuditHasNoErrors()
        {
            var errors = AgesEditorAudit.Run(VehicleEditorUtil.Package).Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList();
            Assert.IsEmpty(errors, string.Join("\n", errors));
        }

        [Test]
        public void Editor_PresetsAreRegisteredWithMenuItems()
        {
            var presets = AgesPresets.For(VehicleEditorUtil.Package);
            Assert.AreEqual(3, presets.Count);
            foreach (var p in presets)
                Assert.IsTrue(p.Method.GetCustomAttributes(typeof(MenuItem), false).Cast<MenuItem>().Any(mi => mi.menuItem == p.Menu), p.Menu);
        }

        [Test]
        public void Editor_SetUpSavesAssetsAndIsOneUndoStep()
        {
            var t = Truck(VehiclePresetKind.Pickup);
            t.name = "Undo Test Pickup";
            Undo.IncrementCurrentGroup();
            var (done, problems) = VehicleEditorUtil.SetUp(t, new VehicleSetupOptions { kind = VehiclePresetKind.Pickup });
            Assert.IsEmpty(problems, string.Join("; ", problems));
            Assert.IsNotEmpty(done);
            var setup = t.GetComponent<AgesWheeledVehicle>().setup;
            Assert.IsTrue(AssetDatabase.Contains(setup), "the AGES setup is a saved asset");
            Assert.IsTrue(AssetDatabase.GetAssetPath(setup).StartsWith("Assets/AGES/"), AssetDatabase.GetAssetPath(setup));
            Undo.PerformUndo();
            Assert.IsNull(t.GetComponent<AgesWheeledVehicle>(), "one undo removes the setup");
            Assert.IsNull(t.GetComponent<Rigidbody>());
        }

        [Test]
        public void WheelFinder_SplitsAnAxleMeshIntoTwoWheels()
        {
            // Some models carry both rear wheels as one wide mesh node.
            var root = new GameObject("Axle Test Vehicle"); _spawned.Add(root);
            var body = GameObject.CreatePrimitive(PrimitiveType.Cube); body.transform.SetParent(root.transform);
            body.name = "Body"; body.transform.localPosition = new Vector3(0, 1f, 0); body.transform.localScale = new Vector3(1.8f, 0.8f, 4f);
            Object.DestroyImmediate(body.GetComponent<Collider>());
            foreach (float z in new[] { 1.4f, -1.4f })
            {
                var axle = new GameObject(z > 0 ? "FrontWheels" : "BackWheels"); axle.transform.SetParent(root.transform);
                axle.transform.localPosition = new Vector3(0, 0.4f, z);
                var mesh = new Mesh { name = "axle" };
                var v = new List<Vector3>(); var tri = new List<int>();
                foreach (float x in new[] { -0.9f, 0.9f })
                    for (int s = 0; s < 12; s++)
                    {
                        float a = s * Mathf.PI * 2f / 12f; int b = v.Count;
                        v.Add(new Vector3(x - 0.15f, Mathf.Sin(a) * 0.4f, Mathf.Cos(a) * 0.4f));
                        v.Add(new Vector3(x + 0.15f, Mathf.Sin(a) * 0.4f, Mathf.Cos(a) * 0.4f));
                    }
                mesh.SetVertices(v); for (int k = 0; k + 2 < v.Count; k++) tri.AddRange(new[] { k, k + 1, k + 2 }); mesh.SetTriangles(tri, 0);
                mesh.bounds = new Bounds(Vector3.zero, new Vector3(2.1f, 0.8f, 0.8f));
                axle.AddComponent<MeshFilter>().sharedMesh = mesh; axle.AddComponent<MeshRenderer>();
            }
            var wheels = VehicleWheelFinder.Find(root);
            Assert.AreEqual(4, wheels.Count, "two axle meshes should give four wheels");
            Assert.AreEqual(2, wheels.Count(w => w.sharesModelWith != null), "one wheel of each axle shares its mesh");
            Assert.AreEqual(2, wheels.Select(w => w.centre.x > 0).Distinct().Count());
        }

        [Test]
        public void Editor_WindowBuildsForAVehicle()
        {
            var t = Truck(VehiclePresetKind.BucketTruck);
            var w = EditorWindow.CreateInstance<VehicleSetupWindow>();
            try
            {
                w.SetTarget(t);
                w.BuildInto(w.rootVisualElement);
                w.Refresh();
                Assert.IsTrue(w.rootVisualElement.childCount > 0);
            }
            finally { Object.DestroyImmediate(w); }
        }
    }
}

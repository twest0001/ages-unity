// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Vehicles;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.VehicleSetup.EditorTools
{
    /// <summary>Vehicle inputs and physics choice, with test sliders for Play mode.</summary>
    [CustomEditor(typeof(VehicleController)), CanEditMultipleObjects]
    public sealed class VehicleControllerInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var test = new AgesSection("Try it (Play mode)", "ages.vehsetup.controller.try");
            var throttle = new Slider("Throttle", -1f, 1f) { showInputField = true };
            var steer = new Slider("Steer", -1f, 1f) { showInputField = true };
            var brake = new Slider("Brake", 0f, 1f) { showInputField = true };
            void Push() { foreach (var t in targets) if (t is VehicleController c) c.SetInput(throttle.value, steer.value, brake.value, 0f); }
            throttle.RegisterValueChangedCallback(_ => Push());
            steer.RegisterValueChangedCallback(_ => Push());
            brake.RegisterValueChangedCallback(_ => Push());
            test.Add(throttle); test.Add(steer); test.Add(brake);
            var live = new Label { name = "speed" };
            live.AddToClassList("ages-muted");
            test.Add(live);
            test.schedule.Execute(() =>
            {
                test.SetEnabled(Application.isPlaying);
                if (target != null) live.text = Application.isPlaying ? $"Speed {((VehicleController)target).SpeedKmh:0.0} km/h" : "Press Play to drive.";
            }).Every(200);
            body.Add(test);
            var phys = new AgesSection("Physics", "ages.vehsetup.controller.physics");
            foreach (string f in new[] { "backend", "kind", "agesVehicle" }) phys.Add(Field(f));
            body.Add(phys);
            var wc = new AgesSection("Wheel colliders", "ages.vehsetup.controller.wc", open: false);
            foreach (string f in new[] { "wheels", "motorTorque", "brakeTorque", "maxSteer", "topSpeed", "steerFadeSpeed" }) wc.Add(Field(f));
            body.Add(wc);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (VehicleController)target;
            if (c.backend == VehicleBackend.AgesVehicles && c.GetComponent<AgesWheeledVehicle>() == null && c.agesVehicle == null)
                yield return AgesIssue.Error("Physics is AGES vehicle but there is no AGES Wheeled Vehicle on this object.", c).At("agesVehicle")
                    .WithFix("Set up vehicle", () => VehicleEditorUtil.SetUp(c.gameObject, new VehicleSetupOptions { kind = c.kind }));
            if (c.backend == VehicleBackend.WheelColliders && c.wheels.Count == 0)
                yield return AgesIssue.Error("No wheel colliders are bound.", c).At("wheels")
                    .WithFix("Set up vehicle", () => VehicleEditorUtil.SetUp(c.gameObject, new VehicleSetupOptions { kind = c.kind, backend = VehicleBackend.WheelColliders }));
            if (c.Body == null)
                yield return AgesIssue.Error("No Rigidbody on this object.", c).WithAddComponent<Rigidbody>(c.gameObject);
        }
    }

    /// <summary>Seats and exit points, with enter and exit buttons for Play mode.</summary>
    [CustomEditor(typeof(VehicleSeats)), CanEditMultipleObjects]
    public sealed class VehicleSeatsInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (VehicleSeats)target;
            if (s.seats.Count == 0)
                yield return AgesIssue.Warning("No seats. Run the vehicle setup to add a driver seat and exit points.", s).At("seats")
                    .WithFix("Set up vehicle", () => VehicleEditorUtil.SetUp(s.gameObject));
            for (int i = 0; i < s.seats.Count; i++)
            {
                var seat = s.seats[i];
                if (seat.seat == null) yield return AgesIssue.Error($"Seat {i + 1} ({seat.label}) has no seat transform.", s).At("seats");
                else if (seat.exits.Count == 0) yield return AgesIssue.Warning($"Seat {i + 1} ({seat.label}) has no exit points: its occupant gets out at the seat.", s).At("seats");
            }
        }
    }

    /// <summary>A tow, winch or recovery point.</summary>
    [CustomEditor(typeof(VehicleAttachPoint)), CanEditMultipleObjects]
    public sealed class VehicleAttachPointInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var p = (VehicleAttachPoint)target;
            if (p.Body == null)
                yield return AgesIssue.Warning("This point is not on a Rigidbody: ropes cannot pull it.", p).At("body");
        }
    }

    /// <summary>Tow rope settings and a hook-up button.</summary>
    [CustomEditor(typeof(VehicleTow)), CanEditMultipleObjects]
    public sealed class VehicleTowInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() => { foreach (var t in targets) if (t is VehicleTow tow) tow.AttachNearest(); }) { text = "Hook up nearest eye (Play mode)" });
            body.Add(new Button(() => { foreach (var t in targets) if (t is VehicleTow tow) tow.Detach(); }) { text = "Release" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var t = (VehicleTow)target;
            if (t.hitch == null && t.GetComponentInChildren<VehicleAttachPoint>(true) == null)
                yield return AgesIssue.Error("No tow hitch on this vehicle.", t).At("hitch")
                    .WithFix("Set up vehicle", () => VehicleEditorUtil.SetUp(t.gameObject));
        }
    }

    /// <summary>Winch settings.</summary>
    [CustomEditor(typeof(VehicleWinch)), CanEditMultipleObjects]
    public sealed class VehicleWinchInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (VehicleWinch)target;
            if (w.drum == null && w.GetComponentInChildren<VehicleAttachPoint>(true) == null)
                yield return AgesIssue.Error("No winch drum on this vehicle.", w).At("drum")
                    .WithFix("Set up vehicle", () => VehicleEditorUtil.SetUp(w.gameObject));
        }
    }

    /// <summary>The boom: parts, limits, outriggers, with sliders to try it.</summary>
    [CustomEditor(typeof(BucketBoom)), CanEditMultipleObjects]
    public sealed class BucketBoomInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var test = new AgesSection("Try it", "ages.vehsetup.boom.try");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => Each(b => b.SetOutriggers(true))) { text = "Outriggers down" });
            row.Add(new Button(() => Each(b => b.SetOutriggers(false))) { text = "Outriggers up" });
            row.Add(new Button(() => Each(b => { Undo.RecordObject(b, "Calibrate boom"); b.Calibrate(); })) { text = "Calibrate axes", tooltip = "Find each part's turning axis from the model (boom folded)" });
            test.Add(row);
            var yaw = new Slider("Turn", -1f, 1f); var low = new Slider("Lower boom", -1f, 1f);
            var up = new Slider("Upper boom", -1f, 1f); var ext = new Slider("Extend", -1f, 1f);
            void Push() => Each(b => b.SetInput(yaw.value, low.value, up.value, ext.value));
            foreach (var s in new[] { yaw, low, up, ext }) { s.RegisterValueChangedCallback(_ => Push()); test.Add(s); }
            var live = new Label { name = "state" };
            live.AddToClassList("ages-muted");
            test.Add(live);
            test.schedule.Execute(() =>
            {
                test.SetEnabled(Application.isPlaying);
                if (target == null) return;
                var b = (BucketBoom)target;
                string reason = b.LockReason;
                live.text = $"Basket {b.BasketHeight:0.0} m high, reach {b.Reach:0.0} m" + (reason.Length > 0 ? ". " + reason : string.Empty);
            }).Every(250);
            body.Add(test);
            var parts = new AgesSection("Parts and axes", "ages.vehsetup.boom.parts");
            foreach (string f in new[] { "turret", "lowerBoom", "upperBoom", "telescope", "basket", "turretAxis", "lowerAxis", "upperAxis", "telescopeAxis" }) parts.Add(Field(f));
            body.Add(parts);
            var limits = new AgesSection("Limits and speeds", "ages.vehsetup.boom.limits");
            foreach (string f in new[] { "yawRange", "lowerRange", "upperRange", "extendRange", "yawSpeed", "lowerSpeed", "upperSpeed", "extendSpeed" }) limits.Add(Field(f));
            body.Add(limits);
            var basket = new AgesSection("Basket", "ages.vehsetup.boom.basket");
            foreach (string f in new[] { "levelBasket", "levelSpeed" }) basket.Add(Field(f));
            body.Add(basket);
            var safety = new AgesSection("Safety and outriggers", "ages.vehsetup.boom.safety");
            foreach (string f in new[] { "requireOutriggers", "outriggers", "outriggerTime", "maxTilt", "maxTruckSpeed" }) safety.Add(Field(f));
            body.Add(safety);
        }

        void Each(System.Action<BucketBoom> act) { foreach (var t in targets) if (t is BucketBoom b) act(b); }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (BucketBoom)target;
            if (!b.HasParts)
                yield return AgesIssue.Error("The boom parts are not all set (turret, lower boom, upper boom, basket).", b).At("turret")
                    .WithFix("Find parts by name", () => VehicleEditorUtil.SetUp(b.gameObject, new VehicleSetupOptions { kind = VehiclePresetKind.BucketTruck }));
            else if (b.GetComponentInChildren<VehicleSeats>(true) == null && b.GetComponentInParent<VehicleSeats>() == null)
                yield return AgesIssue.Info("No Vehicle Seats: nobody can ride in the basket.", b);
            if (b.requireOutriggers && b.outriggers.Count == 0)
                yield return AgesIssue.Info("Outriggers are required but none are set: the boom works without them.", b).At("outriggers");
            if (b.lowerRange.x > b.lowerRange.y || b.upperRange.x > b.upperRange.y || b.extendRange.x > b.extendRange.y)
                yield return AgesIssue.Error("A range has its minimum above its maximum.", b);
        }
    }
}

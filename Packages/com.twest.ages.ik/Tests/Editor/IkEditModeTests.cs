// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using Ages.IK.Editor;
using NUnit.Framework;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace Ages.IK.Tests
{
    public sealed unsafe class IkEditModeTests
    {
        readonly List<GameObject> _made = new List<GameObject>();

        [SetUp]
        public void SetUp() { AgesIkRunner.AutoRun = false; }

        [TearDown]
        public void TearDown()
        {
            AgesIkRunner.Shutdown();
            foreach (var go in _made) if (go) Object.DestroyImmediate(go);
            _made.Clear();
        }

        // ---- helpers -----------------------------------------------------------------------------------

        sealed class Pose
        {
            readonly Transform[] _t; readonly Vector3[] _p; readonly Quaternion[] _r;
            public Pose(Transform root)
            {
                _t = root.GetComponentsInChildren<Transform>();
                _p = new Vector3[_t.Length]; _r = new Quaternion[_t.Length];
                for (int i = 0; i < _t.Length; i++) { _p[i] = _t[i].localPosition; _r[i] = _t[i].localRotation; }
            }
            public void Restore() { for (int i = 1; i < _t.Length; i++) { _t[i].localPosition = _p[i]; _t[i].localRotation = _r[i]; } }
        }

        (GameObject go, AgesIkCharacter ik, Pose pose) NewHuman(Vector3 at, string name = "Human")
        {
            var go = TestHumanoid.Create(name);
            go.transform.position = at;
            _made.Add(go);
            var pose = new Pose(go.transform);
            var ik = go.AddComponent<AgesIkCharacter>();
            Assert.IsTrue(ik.Build(), ik.Error);
            AgesIkRunner.Add(ik);
            return (go, ik, pose);
        }

        static Transform Bone(GameObject go, HumanBodyBones b) => go.GetComponent<Animator>().GetBoneTransform(b);

        static Vector3 PalmCentre(GameObject go, bool left)
        {
            var wrist = Bone(go, left ? HumanBodyBones.LeftHand : HumanBodyBones.RightHand);
            var f = (int)(left ? HumanBodyBones.LeftThumbProximal : HumanBodyBones.RightThumbProximal);
            var mean = Vector3.zero;
            for (int k = 1; k <= 4; k++) mean += Bone(go, (HumanBodyBones)(f + k * 3)).position;
            return (wrist.position + mean / 4f) * 0.5f;
        }

        static float DistToLine(Vector3 p, Vector3 a, Vector3 dir) => Vector3.Cross(p - a, dir.normalized).magnitude;

        // ---- tests ---------------------------------------------------------------------------------------

        [Test]
        public void BindingStructSizesMatchTheNativeLibrary()
        {
            foreach (var (name, type, size) in AgesIkH.Structs)
                Assert.AreEqual(size, Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf(type), name);
        }

        [Test]
        public void LibraryOpensWithTheExpectedApiVersion()
        {
            var handle = IkSystem.Open();
            Assert.AreEqual(AgesIkH.AGES_IK_API_MAJOR, handle.Desc->api_major);
        }

        [Test]
        public void HumanoidRigBuildsFromTheMecanimAvatar()
        {
            var (go, ik, _) = NewHuman(Vector3.zero);
            Assert.AreEqual(4, ik.Rig.LimbCount);
            Assert.AreEqual(2, ik.Rig.HandCount);
            Assert.AreEqual(2, ik.Rig.FootCount);
            Assert.IsTrue(ik.Rig.LimbLengths(0, out float upper, out float lower));
            Assert.AreEqual(0.29f, upper, 0.01f);
            Assert.AreEqual(0.27f, lower, 0.01f);
        }

        [Test]
        public void LimbReachesATargetWithAPole()
        {
            var (go, ik, pose) = NewHuman(Vector3.zero);
            var target = new GameObject("target").transform; _made.Add(target.gameObject);
            var pole = new GameObject("pole").transform; _made.Add(pole.gameObject);
            var shoulder = Bone(go, HumanBodyBones.RightUpperArm).position;
            target.position = shoulder + new Vector3(-0.2f, -0.1f, 0.35f);
            pole.position = shoulder + new Vector3(-0.2f, -0.6f, 0f);
            var l = ik.Reach(AgesIkProfile.RightArm, target);
            l.pole = pole;
            ik.footPlacement.enabled = false;
            pose.Restore();
            AgesIkRunner.Run(0.016f);
            var hand = Bone(go, HumanBodyBones.RightHand).position;
            Assert.Less(Vector3.Distance(hand, target.position), 0.01f);
            Assert.Less(Bone(go, HumanBodyBones.RightLowerArm).position.y, shoulder.y - 0.05f, "elbow bends toward the pole");
        }

        [Test]
        public void SteeringWheelGripAtFullLock()
        {
            var (go, ik, pose) = NewHuman(Vector3.zero);
            ik.footPlacement.enabled = false;
            var wheel = new GameObject("Wheel").transform; _made.Add(wheel.gameObject);
            wheel.position = new Vector3(0f, 1.30f, 0.22f);
            wheel.rotation = Quaternion.LookRotation(Vector3.back, Vector3.up); // its Z faces the driver
            const float rim = 0.19f, tube = 0.017f;
            ik.gripBlendTime = 0.01f;
            // Hand over hand: each hand holds a point that turns with the wheel and lets go for a fresh hold at its home
            // position (9 and 3 o'clock) once the point has turned more than 45 degrees away from it.
            var holds = new[] { (hand: "LeftHand", left: true, home: 180f, point: (AgesGripPoint)null, local: 180f),
                                (hand: "RightHand", left: false, home: 0f, point: (AgesGripPoint)null, local: 0f) };
            float worstPalm = 0, worstFinger = 0;
            int frames = 0, regrips = 0, unreachable = 0;
            for (float angle = -540f; angle <= 540f; angle += 15f)
            {
                wheel.localRotation = Quaternion.Euler(0, 0, angle);
                for (int h = 0; h < holds.Length; h++)
                {
                    var hold = holds[h];
                    float away = Mathf.DeltaAngle(hold.home, hold.local + angle);
                    if (hold.point == null || Mathf.Abs(away) > 45f)
                    {
                        if (hold.point != null) { Object.DestroyImmediate(hold.point.gameObject); regrips++; }
                        hold.local = hold.home - angle;
                        hold.point = AgesGripPoint.CreateOnRim(wheel, rim, tube, hold.local, -60f, hold.hand);
                        ik.Grip(hold.hand, hold.point);
                        holds[h] = hold;
                    }
                }
                for (int i = 0; i < 3; i++) { pose.Restore(); AgesIkRunner.Run(0.1f); }
                foreach (var hold in holds)
                {
                    frames++;
                    var report = ik.Report(AgesIkH.AGES_IKX_GOAL_GRIP, hold.hand);
                    if (report.HasValue && report.Value.outOfReach) unreachable++;
                    float palm = Mathf.Abs(DistToLine(PalmCentre(go, hold.left), hold.point.Centre, hold.point.Axis) - tube);
                    worstPalm = Mathf.Max(worstPalm, palm);
                    var f = (int)(hold.left ? HumanBodyBones.LeftThumbProximal : HumanBodyBones.RightThumbProximal);
                    for (int k = 1; k <= 4; k++)
                    {
                        var dist = DistToLine(Bone(go, (HumanBodyBones)(f + k * 3 + 2)).position, hold.point.Centre, hold.point.Axis);
                        worstFinger = Mathf.Max(worstFinger, Mathf.Abs(dist - tube));
                    }
                    Assert.Less(palm, 0.03f, $"palm at wheel angle {angle} ({hold.hand})");
                }
            }
            Debug.Log($"IKRESULT wheel: palm within {worstPalm * 100f:0.00} cm, fingertip joints within {worstFinger * 100f:0.00} cm of the rim over -540..540 deg " +
                      $"({frames} hand poses, {regrips} re-grips, {unreachable} beyond the arm's reach)");
            Assert.Less(worstFinger, 0.045f, "fingers wrapped");
        }

        // A seated first-person driver as a game drives it: the animation re-keys only rotations (bone positions keep
        // whatever the last solve left), the head, neck and thighs are collapsed to a hair's width, the rig is built
        // after that, the truck is yawed and tilted, and the body root is moved every frame to follow the camera.
        [Test]
        public void SeatedDriverWithHiddenHeadAndLegsKeepsItsArms()
        {
            var go = TestHumanoid.Create("Driver");
            _made.Add(go);
            var truck = new GameObject("Truck").transform; _made.Add(truck.gameObject);
            truck.rotation = Quaternion.Euler(0f, 90f, 0f);
            go.transform.SetParent(truck, false);
            go.transform.rotation = truck.rotation;
            var all = go.GetComponentsInChildren<Transform>();
            var restRot = new Quaternion[all.Length];
            for (int i = 0; i < all.Length; i++) restRot[i] = all[i].localRotation;
            void Rekey() { for (int i = 1; i < all.Length; i++) all[i].localRotation = restRot[i]; }   // rotations only: never positions

            foreach (var b in new[] { HumanBodyBones.Head, HumanBodyBones.Neck, HumanBodyBones.LeftUpperLeg, HumanBodyBones.RightUpperLeg })
            {
                var t = Bone(go, b);
                if (t != null) t.localScale = Vector3.one * 0.0001f;
            }
            var ik = go.AddComponent<AgesIkCharacter>();
            ik.footPlacement.enabled = false;
            Assert.IsTrue(ik.Build(), ik.Error);
            AgesIkRunner.Add(ik);

            var armLen = new Dictionary<bool, float>();
            foreach (bool left in new[] { true, false })
                armLen[left] = Vector3.Distance(Bone(go, left ? HumanBodyBones.LeftUpperArm : HumanBodyBones.RightUpperArm).position, Bone(go, left ? HumanBodyBones.LeftLowerArm : HumanBodyBones.RightLowerArm).position)
                             + Vector3.Distance(Bone(go, left ? HumanBodyBones.LeftLowerArm : HumanBodyBones.RightLowerArm).position, Bone(go, left ? HumanBodyBones.LeftHand : HumanBodyBones.RightHand).position);

            var pivot = new GameObject("Wheel").transform; _made.Add(pivot.gameObject);
            pivot.SetParent(truck, false);
            pivot.localPosition = new Vector3(0f, 1.25f, 0.30f);
            pivot.localRotation = Quaternion.LookRotation(Quaternion.Euler(-25f, 0f, 0f) * Vector3.back, Vector3.up);
            const float rim = 0.19f, tube = 0.017f;
            ik.gripBlendTime = 0.01f;
            var home = new[] { 180f, 0f };
            var points = new AgesGripPoint[2];
            var names = new[] { "LeftHand", "RightHand" };
            for (int h = 0; h < 2; h++) { points[h] = AgesGripPoint.CreateOnRim(pivot, rim, tube, home[h], -60f, names[h]); ik.Grip(names[h], points[h]); }

            float worstStretch = 0f, worstError = 0f; int frames = 0, far = 0;
            var rootHome = go.transform.localPosition;
            // 3 turns of the wheel to full lock and back, with the camera-follow nudge of the body every frame
            for (int frame = 0; frame < 480; frame++)
            {
                float angle = Mathf.Sin(frame * 0.045f) * 150f;
                pivot.localRotation = Quaternion.LookRotation(Quaternion.Euler(-25f, 0f, 0f) * Vector3.back, Vector3.up) * Quaternion.Euler(0f, 0f, angle);
                go.transform.localPosition = rootHome + new Vector3(0.01f * Mathf.Sin(frame * 0.3f), 0f, 0.02f * Mathf.Cos(frame * 0.2f));
                Rekey();
                AgesIkRunner.Run(0.016f);
                foreach (var t in all)
                {
                    Assert.IsFalse(float.IsNaN(t.position.x) || float.IsNaN(t.position.y) || float.IsNaN(t.position.z) || float.IsInfinity(t.position.x), $"frame {frame}: {t.name} position is not finite");
                    if (t != Bone(go, HumanBodyBones.Head) && t != Bone(go, HumanBodyBones.Neck) && t != Bone(go, HumanBodyBones.LeftUpperLeg) && t != Bone(go, HumanBodyBones.RightUpperLeg))
                        Assert.IsFalse(t.parent != null && t.parent.lossyScale.x > 0.5f && t.lossyScale.x < 0.5f, $"frame {frame}: {t.name} collapsed");
                }
                for (int h = 0; h < 2; h++)
                {
                    bool left = h == 0;
                    var up = Bone(go, left ? HumanBodyBones.LeftUpperArm : HumanBodyBones.RightUpperArm);
                    var hand = Bone(go, left ? HumanBodyBones.LeftHand : HumanBodyBones.RightHand);
                    float reach = Vector3.Distance(up.position, hand.position) / armLen[left];
                    worstStretch = Mathf.Max(worstStretch, reach);
                    Assert.Less(reach, 1.13f, $"frame {frame}: the {names[h]} arm is stretched to {reach:0.00} of its length");
                    frames++;
                    var report = ik.Report(AgesIkH.AGES_IKX_GOAL_GRIP, names[h]);
                    if (report.HasValue && report.Value.outOfReach) { far++; continue; }
                    float palm = Mathf.Abs(DistToLine(PalmCentre(go, left), points[h].Centre, points[h].Axis) - tube);
                    worstError = Mathf.Max(worstError, palm);
                }
            }
            Debug.Log($"IKRESULT seated driver: arms never longer than {worstStretch:0.000} of their length, palm within {worstError * 100f:0.00} cm of the rim over {frames} hand poses ({far} beyond reach)");
            Assert.Less(worstError, 0.04f, "palm on the rim");
        }

        // A car's wheel rim is thin (1.35 cm tube radius): the fingers must wrap it, not lie across its top, nothing may
        // pass through the tube, and the thumb closes on it from the side opposite the palm.
        [Test]
        public void ThinRimIsWrappedByTheFingersAndOpposedByTheThumb()
        {
            var (go, ik, pose) = NewHuman(Vector3.zero);
            ik.footPlacement.enabled = false;
            var wheel = new GameObject("Wheel").transform; _made.Add(wheel.gameObject);
            wheel.position = new Vector3(0f, 1.30f, 0.22f);
            wheel.rotation = Quaternion.LookRotation(Vector3.back, Vector3.up);
            const float rim = 0.19f, tube = 0.0135f;
            ik.gripBlendTime = 0.01f;
            var holds = new[] { (hand: "LeftHand", left: true, home: 180f, point: (AgesGripPoint)null, local: 180f),
                                (hand: "RightHand", left: false, home: 0f, point: (AgesGripPoint)null, local: 0f) };
            float worstPalm = 0f, worstPen = 0f, worstThumbSide = -1f;
            int poses = 0, wrapped = 0, fingers = 0;
            for (float angle = -150f; angle <= 150f; angle += 15f)
            {
                wheel.localRotation = Quaternion.Euler(0, 0, angle);
                for (int h = 0; h < holds.Length; h++)
                {
                    var hold = holds[h];
                    if (hold.point == null || Mathf.Abs(Mathf.DeltaAngle(hold.home, hold.local + angle)) > 45f)
                    {
                        if (hold.point != null) Object.DestroyImmediate(hold.point.gameObject);
                        hold.local = hold.home - angle;
                        hold.point = AgesGripPoint.CreateOnRim(wheel, rim, tube, hold.local, -60f, hold.hand);
                        ik.Grip(hold.hand, hold.point);
                        holds[h] = hold;
                    }
                }
                for (int i = 0; i < 3; i++) { pose.Restore(); AgesIkRunner.Run(0.1f); }
                foreach (var hold in holds)
                {
                    var report = ik.Report(AgesIkH.AGES_IKX_GOAL_GRIP, hold.hand);
                    if (report.HasValue && report.Value.outOfReach) continue;
                    poses++;
                    var c = hold.point.Centre; var ax = hold.point.Axis; var palmDir = hold.point.Contact;
                    worstPalm = Mathf.Max(worstPalm, Mathf.Abs(DistToLine(PalmCentre(go, hold.left), c, ax) - tube));
                    var f = (int)(hold.left ? HumanBodyBones.LeftThumbProximal : HumanBodyBones.RightThumbProximal);
                    // fingers 1..4: no joint inside the tube, and the distal joint wrapped round it
                    for (int k = 1; k <= 4; k++)
                    {
                        fingers++;
                        for (int j = 0; j < 3; j++) worstPen = Mathf.Max(worstPen, tube - DistToLine(Bone(go, (HumanBodyBones)(f + k * 3 + j)).position, c, ax));
                        if (DistToLine(Bone(go, (HumanBodyBones)(f + k * 3 + 2)).position, c, ax) < tube + 0.03f) wrapped++;
                    }
                    var thumbTip = Bone(go, (HumanBodyBones)(f + 2)).position - c;
                    var perp = thumbTip - ax.normalized * Vector3.Dot(thumbTip, ax.normalized);
                    worstThumbSide = Mathf.Max(worstThumbSide, Vector3.Dot(perp, palmDir));
                }
            }
            Debug.Log($"IKRESULT thin rim: palm within {worstPalm * 100f:0.00} cm, deepest joint {worstPen * 100f:0.00} cm inside the tube, {wrapped}/{fingers} distal finger joints wrapped, thumb tip {worstThumbSide * 100f:0.00} cm on the palm side at worst ({poses} hand poses)");
            Assert.Less(worstPalm, 0.03f, "palm on the rim");
            Assert.Less(worstPen, 0.008f, "no finger joint passes through the tube");
            Assert.GreaterOrEqual(wrapped, fingers * 3 / 4, "distal finger joints wrapped");
            Assert.Less(worstThumbSide, 0.01f, "thumb opposes the fingers");
        }

        // The caller can own the hand roll: the hand takes the given rotation and, with curl 0, the fingers stay as animated.
        [Test]
        public void CallerCanOwnTheHandRollAndTheFingers()
        {
            var (go, ik, pose) = NewHuman(Vector3.zero);
            ik.footPlacement.enabled = false;
            ik.gripBlendTime = 0.01f;
            var wheel = new GameObject("Wheel").transform; _made.Add(wheel.gameObject);
            wheel.position = new Vector3(0f, 1.30f, 0.22f);
            wheel.rotation = Quaternion.LookRotation(Vector3.back, Vector3.up);
            var point = AgesGripPoint.CreateOnRim(wheel, 0.19f, 0.0135f, 0f, -60f, "RightHand");
            var roll = new GameObject("Roll").transform; _made.Add(roll.gameObject);
            roll.rotation = Quaternion.LookRotation(Vector3.forward, Vector3.down) * Quaternion.Euler(0f, 0f, 25f);
            ik.Grip("RightHand", point);
            var binding = ik.grips.Find(b => b.hand == "RightHand");
            binding.handRoll = roll; binding.curl = 0f;
            var thumb = Bone(go, HumanBodyBones.RightThumbProximal);
            var index = Bone(go, HumanBodyBones.RightIndexIntermediate);
            for (int i = 0; i < 3; i++) pose.Restore();
            var thumbBefore = thumb.localRotation; var indexBefore = index.localRotation;
            for (int i = 0; i < 3; i++) { pose.Restore(); AgesIkRunner.Run(0.1f); }
            Assert.Less(Quaternion.Angle(Bone(go, HumanBodyBones.RightHand).rotation, roll.rotation), 1f, "hand rotation is the caller's");
            Assert.Less(Quaternion.Angle(thumb.localRotation, thumbBefore), 0.5f, "thumb untouched");
            Assert.Less(Quaternion.Angle(index.localRotation, indexBefore), 0.5f, "fingers untouched");
        }

        [Test]
        public void FeetStayPlantedOnASlopeAndAStep()
        {
            var ground = GameObject.CreatePrimitive(PrimitiveType.Cube); _made.Add(ground);
            ground.transform.localScale = new Vector3(6, 0.2f, 6);
            var (go, ik, pose) = NewHuman(Vector3.zero);
            var normal = Vector3.up;
            float ankle = ankleHeightOf(ik);
            Debug.Log($"IKRESULT ref: hips {ik.Rig.RefPose[ik.Rig.PelvisBone].pos.y:0.000}, left ankle {ik.Rig.RefPose[ik.Rig.LimbEnd(2)].pos.y:0.000}, real ankle {ankle:0.000}");
            float worst = 0;
            foreach (float pitch in new[] { 0f, 12f, 20f })
            {
                ground.transform.rotation = Quaternion.Euler(pitch, 0, 0);
                // top face passes through the origin, tilted about X
                ground.transform.position = ground.transform.rotation * new Vector3(0, -0.1f, 0);
                normal = ground.transform.rotation * Vector3.up;
                Physics.SyncTransforms();
                ik.Rig.ResetHistory();
                for (int i = 0; i < 40; i++) { pose.Restore(); AgesIkRunner.Run(0.02f); }
                foreach (var b in new[] { HumanBodyBones.LeftFoot, HumanBodyBones.RightFoot })
                {
                    float dist = Vector3.Dot(Bone(go, b).position, normal);
                    worst = Mathf.Max(worst, Mathf.Abs(dist - ankle));
                    Debug.Log($"IKRESULT slope pitch {pitch} {b}: {dist * 100f:0.0} cm above the plane, ankle height {ankle * 100f:0.0} cm, hips {Bone(go, HumanBodyBones.Hips).position.y:0.000}");
                }
            }
            Debug.Log($"IKRESULT slopes: ankle height off by at most {worst * 100f:0.0} cm");
            Assert.Less(worst, 0.04f);
        }


        [Test]
        public void FeetFollowAStep()
        {
            var low = GameObject.CreatePrimitive(PrimitiveType.Cube); _made.Add(low);
            low.transform.localScale = new Vector3(3, 0.2f, 6); low.transform.position = new Vector3(-1.5f, -0.1f, 0);
            var high = GameObject.CreatePrimitive(PrimitiveType.Cube); _made.Add(high);
            high.transform.localScale = new Vector3(3, 0.2f, 6); high.transform.position = new Vector3(1.5f, 0.12f - 0.1f, 0);
            Physics.SyncTransforms();
            var (go, ik, pose) = NewHuman(Vector3.zero);
            float ankle = ankleHeightOf(ik);
            for (int i = 0; i < 60; i++) { pose.Restore(); AgesIkRunner.Run(0.02f); }
            float left = Bone(go, HumanBodyBones.LeftFoot).position.y - 0.12f;   // the left foot (x > 0) stands on the step
            float right = Bone(go, HumanBodyBones.RightFoot).position.y;
            float pelvis = Bone(go, HumanBodyBones.Hips).position.y - 0.95f;
            Debug.Log($"IKRESULT step: left ankle {left * 100f:0.0} cm and right ankle {right * 100f:0.0} cm above their ground (rest {ankle * 100f:0.0}), pelvis moved {pelvis * 100f:0.0} cm");
            Assert.AreEqual(ankle, left, 0.02f);
            Assert.AreEqual(ankle, right, 0.02f);
            Assert.Less(Mathf.Abs(pelvis), 0.03f, "the pelvis follows the lower foot, so the high leg bends");
        }

        static float ankleHeightOf(AgesIkCharacter ik)
        {
            var foot = ik.Rig.Bones[ik.Rig.LimbEnd(2)];
            return foot.position.y - ik.Root.position.y; // T-pose ankle height with the character standing on the origin
        }

        [Test]
        public void FullBodyReachesBeyondTheArms()
        {
            var (go, ik, pose) = NewHuman(Vector3.zero);
            ik.footPlacement.enabled = false;
            var target = new GameObject("target").transform; _made.Add(target.gameObject);
            var shoulder = Bone(go, HumanBodyBones.RightUpperArm).position;
            target.position = shoulder + new Vector3(-0.05f, -0.45f, 0.75f); // ~0.88 m, the arm is 0.56 m
            var e = new IkEffectorBinding { bone = IkBone.Of(HumanBodyBones.RightHand), target = target, weight = 1f };
            ik.effectors.Add(e);
            for (int i = 0; i < 4; i++) { pose.Restore(); AgesIkRunner.Run(0.016f); }
            float err = Vector3.Distance(Bone(go, HumanBodyBones.RightHand).position, target.position);
            Debug.Log($"IKRESULT fbik: hand {err * 100f:0.0} cm from a target 88 cm from the shoulder");
            Assert.Less(err, 0.08f);
            Assert.Greater(Vector3.Distance(Bone(go, HumanBodyBones.Hips).position, new Vector3(0, 0.95f, 0)), 0.005f, "the body moved");
        }

        [Test]
        public void CrowdOf200HumanoidsSolvesInMilliseconds()
        {
            var ground = GameObject.CreatePrimitive(PrimitiveType.Cube); _made.Add(ground);
            ground.transform.localScale = new Vector3(100, 0.2f, 100);
            ground.transform.position = new Vector3(0, -0.1f, 0);
            Physics.SyncTransforms();
            var wheel = new GameObject("Wheel").transform; _made.Add(wheel.gameObject);
            wheel.position = new Vector3(0f, 1.15f, 0.42f);
            wheel.rotation = Quaternion.LookRotation(Vector3.back, Vector3.up);
            var grip = AgesGripPoint.CreateOnRim(wheel, 0.19f, 0.017f, 0f);
            const int n = 200;
            var poses = new List<Pose>();
            for (int i = 0; i < n; i++)
            {
                var (go, ik, pose) = NewHuman(new Vector3((i % 20) * 1.5f, 0, (i / 20) * 1.5f), "Crowd " + i);
                ik.Grip("RightHand", grip);
                ik.gripBlendTime = 0.01f;
                poses.Add(pose);
            }
            for (int warm = 0; warm < 3; warm++) { foreach (var p in poses) p.Restore(); AgesIkRunner.Run(0.016f); }
            var times = new List<double>();
            IkStats last = default;
            for (int frame = 0; frame < 10; frame++)
            {
                foreach (var p in poses) p.Restore();
                var sw = Stopwatch.StartNew();
                AgesIkRunner.Run(0.016f);
                times.Add(sw.Elapsed.TotalMilliseconds);
                last = AgesIkRunner.Stats;
            }
            times.Sort();
            Debug.Log($"IKRESULT crowd: {last.characters} characters, {last.bones} bones, {last.goals} goals: median {times[times.Count / 2]:0.00} ms per frame " +
                      $"(goals {last.gatherMs:0.00}, jobs {last.jobsMs:0.00}, results {last.applyMs:0.00})");
            Assert.AreEqual(n, last.characters);
            Assert.Less(times[times.Count / 2], 40.0);
        }
    }
}

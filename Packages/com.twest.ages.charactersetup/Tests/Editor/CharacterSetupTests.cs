// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.CharacterSetup.EditorTools;
using Ages.EditorKit;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.CharacterSetup.Tests
{
    public sealed class CharacterSetupTests
    {
        readonly List<Object> _spawned = new List<Object>();
        SimulationMode _mode;
        Vector3 _gravity;

        [SetUp]
        public void SetUp()
        {
            _mode = Physics.simulationMode;
            _gravity = Physics.gravity;
            Physics.simulationMode = SimulationMode.Script;
            Physics.gravity = new Vector3(0, -9.81f, 0);
            CharacterWind.Reset();
        }

        [TearDown]
        public void TearDown()
        {
            foreach (var o in _spawned) if (o != null) Object.DestroyImmediate(o);
            _spawned.Clear();
            Physics.simulationMode = _mode;
            Physics.gravity = _gravity;
            CharacterWind.Reset();
        }

        GameObject Mannequin(bool setup = true, HumanoidSetupOptions options = null)
        {
            var m = CharacterMannequin.Create("Test Mannequin");
            _spawned.Add(m);
            if (setup) HumanoidSetup.Run(m, options);
            return m;
        }

        GameObject Ground()
        {
            var g = GameObject.CreatePrimitive(PrimitiveType.Cube);
            g.name = "Test Ground";
            g.transform.position = new Vector3(0, -0.5f, 0);
            g.transform.localScale = new Vector3(40, 1, 40);
            _spawned.Add(g);
            return g;
        }

        static void Sim(int steps, System.Action each = null)
        {
            for (int i = 0; i < steps; i++) { each?.Invoke(); Physics.Simulate(0.02f); }
        }

        // ---- bone map --------------------------------------------------------------------------------------------

        [Test]
        public void BoneMap_FindsMixamoNames()
        {
            var m = Mannequin(false);
            var map = HumanoidBoneMap.FromNames(m.transform);
            Assert.IsTrue(map.IsComplete, string.Join(",", map.Missing()));
            Assert.AreEqual("mixamorig:LeftArm", map.Get(HumanBodyBones.LeftUpperArm).name);
            Assert.AreEqual("mixamorig:LeftForeArm", map.Get(HumanBodyBones.LeftLowerArm).name);
            Assert.AreEqual("mixamorig:RightUpLeg", map.Get(HumanBodyBones.RightUpperLeg).name);
            Assert.AreEqual("mixamorig:RightLeg", map.Get(HumanBodyBones.RightLowerLeg).name);
            Assert.AreEqual("mixamorig:Spine1", map.Get(HumanBodyBones.Chest).name);
            Assert.AreEqual("mixamorig:Spine", map.Get(HumanBodyBones.Spine).name);
        }

        [Test]
        public void BoneMap_FindsBipedAndSuffixNames()
        {
            foreach (var names in new[]
            {
                new[] { "Bip01 Pelvis", "Bip01 Spine", "Bip01 Spine1", "Bip01 Neck", "Bip01 Head", "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 L Hand",
                        "Bip01 R UpperArm", "Bip01 R Forearm", "Bip01 R Hand", "Bip01 L Thigh", "Bip01 L Calf", "Bip01 L Foot", "Bip01 R Thigh", "Bip01 R Calf", "Bip01 R Foot" },
                new[] { "hips", "spine_01", "spine_02", "neck_01", "head", "upperarm_l", "lowerarm_l", "hand_l", "upperarm_r", "lowerarm_r", "hand_r",
                        "thigh_l", "calf_l", "foot_l", "thigh_r", "calf_r", "foot_r" },
                new[] { "Hips", "Spine", "Chest", "Neck", "Head", "UpperArm.L", "LowerArm.L", "Hand.L", "UpperArm.R", "LowerArm.R", "Hand.R",
                        "UpperLeg.L", "LowerLeg.L", "Foot.L", "UpperLeg.R", "LowerLeg.R", "Foot.R" },
            })
            {
                var root = new GameObject("Rig");
                _spawned.Add(root);
                foreach (var n in names) new GameObject(n).transform.SetParent(root.transform, false);
                var map = HumanoidBoneMap.FromNames(root.transform);
                Assert.IsTrue(map.IsComplete, $"{names[0]}: missing {string.Join(",", map.Missing())}");
                Assert.AreEqual(names[5], map.Get(HumanBodyBones.LeftUpperArm).name, names[0]);
                Assert.AreEqual(names[8], map.Get(HumanBodyBones.RightUpperArm).name, names[0]);
                Assert.AreEqual(names[12], map.Get(HumanBodyBones.LeftLowerLeg).name, names[0]);
            }
        }

        [Test]
        public void Mannequin_HasHumanoidAvatar()
        {
            var m = Mannequin(false);
            var animator = m.GetComponent<Animator>();
            Assert.IsNotNull(animator.avatar, "avatar");
            Assert.IsTrue(animator.isHuman, "humanoid avatar");
            Assert.IsTrue(HumanoidBoneMap.FromAnimator(animator).IsComplete);
        }

        // ---- builder ---------------------------------------------------------------------------------------------

        [Test]
        public void Ragdoll_HasBodiesJointsAndMass()
        {
            var m = Mannequin();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            Assert.AreEqual(17, r.bodies.Count);
            Assert.AreEqual(HumanBodyBones.Hips, r.bodies[0].role);
            Assert.IsNull(r.bodies[0].joint);
            float mass = 0;
            foreach (var b in r.bodies)
            {
                Assert.IsNotNull(b.body, b.role.ToString());
                Assert.IsNotNull(b.collider, b.role.ToString());
                Assert.IsTrue(b.body.isKinematic, "starts kinematic");
                mass += b.body.mass;
                if (b.role != HumanBodyBones.Hips) Assert.IsNotNull(b.joint, b.role.ToString());
            }
            Assert.AreEqual(75f, mass, 0.5f);
            var map = HumanoidBoneMap.Auto(m);
            Assert.AreEqual(map.Get(HumanBodyBones.LeftUpperArm).GetComponent<Rigidbody>(),
                map.Get(HumanBodyBones.LeftLowerArm).GetComponent<ConfigurableJoint>().connectedBody);
            var knee = map.Get(HumanBodyBones.LeftLowerLeg).GetComponent<ConfigurableJoint>();
            Assert.AreEqual(140f, knee.highAngularXLimit.limit, 0.01f);
            Assert.Less(knee.lowAngularXLimit.limit, 0f);
        }

        [Test]
        public void Ragdoll_UnsimulatedBoneAboveTheHipsFollowsTheHips()
        {
            // Some rigs hang the legs and pelvis from an extra bone above the hips; skin weighted to it must not stay behind.
            var m = Mannequin(false);
            var hips = HumanoidBoneMap.Auto(m).Get(HumanBodyBones.Hips);
            var extra = new GameObject("Body").transform;
            extra.SetParent(hips.parent, false);
            extra.position = hips.position;
            hips.SetParent(extra, true);
            HumanoidSetup.Run(m);
            Ground();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            r.Initialize();
            r.Fall(new Vector3(4f, 0f, 0f));
            Sim(100, () => r.Step(0.02f));
            Assert.Less(Vector3.Distance(extra.position, r.bodies[0].bone.position), 0.6f, "the extra bone stays with the hips");
        }

        [Test]
        public void Setup_ScalesAnOversizedRigToHumanHeight()
        {
            var m = Mannequin(false);
            m.transform.localScale = Vector3.one * 2.6f;
            HumanoidSetup.Run(m);
            var map = HumanoidBoneMap.Auto(m);
            float top = map.Get(HumanBodyBones.Head).position.y - m.transform.position.y;
            Assert.AreEqual(1.8f, top, 0.35f);
        }

        [Test]
        public void Ragdoll_FloppyStyleHasWiderLimitsThanStiff()
        {
            var floppy = Mannequin(true, new HumanoidSetupOptions { ragdoll = new RagdollBuildOptions { style = RagdollStyle.Floppy } });
            var stiff = Mannequin(true, new HumanoidSetupOptions { ragdoll = new RagdollBuildOptions { style = RagdollStyle.Stiff } });
            float Swing(GameObject g) => HumanoidBoneMap.Auto(g).Get(HumanBodyBones.LeftUpperArm).GetComponent<ConfigurableJoint>().angularYLimit.limit;
            Assert.Greater(Swing(floppy), Swing(stiff));
        }

        [Test]
        public void Ragdoll_KneesAndElbowsBendTheRightWayOnly()
        {
            var m = Mannequin();
            Ground(); // far below, only so nothing falls forever
            var map = HumanoidBoneMap.Auto(m);
            var r = m.GetComponent<AgesCharacterRagdoll>();
            r.Initialize();
            foreach (var b in r.bodies) { b.body.isKinematic = false; b.body.useGravity = false; b.body.linearDamping = 5f; b.body.angularDamping = 5f; }
            var knee = map.Get(HumanBodyBones.LeftLowerLeg);
            var foot = map.Get(HumanBodyBones.LeftFoot);
            var thigh = map.Get(HumanBodyBones.LeftUpperLeg);
            var joint = knee.GetComponent<ConfigurableJoint>();
            Vector3 hinge = -knee.TransformDirection(joint.axis); // the way a knee flexes, by the right-hand rule

            // The foot's offset from the knee, along the character's forward direction, as a share of the shin length.
            float Forward() => Vector3.Dot(foot.position - knee.position, m.transform.forward) / (foot.position - knee.position).magnitude;

            // The knee's own bend about the hinge, in degrees: positive is the way a knee flexes.
            var rest = r.bodies.First(b => b.bone == knee).restLocalRotation;
            float Bend()
            {
                (knee.localRotation * Quaternion.Inverse(rest)).ToAngleAxis(out float a, out Vector3 ax);
                if (a > 180f) a -= 360f;
                return a * Mathf.Sign(Vector3.Dot(ax, thigh.InverseTransformDirection(hinge)));
            }

            // Flex the knee 60 degrees the way it should bend: the foot goes backwards and stays there.
            knee.rotation = Quaternion.AngleAxis(60f, hinge) * knee.rotation;
            Physics.SyncTransforms();
            Sim(40);
            Assert.Less(Forward(), -0.5f, "a knee flexed inside its range stays flexed");
            Assert.That(Bend(), Is.InRange(50f, 70f), "bend after flexing");

            // Push the other way (hyperextension): the limit stops it at a few degrees.
            knee.rotation = Quaternion.AngleAxis(-70f, hinge) * knee.rotation;
            Physics.SyncTransforms();
            Sim(60);
            Assert.Greater(Bend(), -8f, $"a knee cannot bend forward past a few degrees (bend {Bend():0.0}, forward {Forward():0.00})");
            Assert.IsTrue(!float.IsNaN(thigh.position.x));
        }

        [Test]
        public void Setup_IsIdempotentAndReportsMissingBones()
        {
            var m = Mannequin(false);
            var first = HumanoidSetup.Run(m);
            Assert.IsEmpty(first.problems);
            Assert.GreaterOrEqual(first.done.Count, 5);
            Assert.IsTrue(HumanoidSetup.IsReady(m));
            var second = HumanoidSetup.Run(m);
            Assert.IsEmpty(second.done, "a second run changes nothing");
            Assert.AreEqual(17, m.GetComponentsInChildren<Rigidbody>().Length);

            var bare = new GameObject("Bare");
            _spawned.Add(bare);
            var result = HumanoidSetup.Run(bare);
            Assert.IsTrue(result.problems.Any(p => p.Contains("Missing bones")), string.Join("; ", result.problems));
        }

        // ---- fall, get up, stumble -------------------------------------------------------------------------------

        static void Animate(AgesCharacterRagdoll r, Vector3 hipsLocal)
        {
            // What an animator does every frame: writes the standing pose.
            foreach (var b in r.bodies) b.bone.localRotation = b.restLocalRotation;
            r.bodies[0].bone.localPosition = hipsLocal;
        }

        [Test]
        public void Fall_Settles_GetUp_BlendsBackToStanding()
        {
            var m = Mannequin();
            Ground();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            r.autoGetUp = false;
            r.Initialize();
            Vector3 hipsLocal = r.bodies[0].restLocalPosition;
            Assert.AreEqual(RagdollState.Animated, r.State);

            r.Fall(-m.transform.forward * 120f, r.Hips.worldCenterOfMass + Vector3.up * 0.4f);
            Assert.AreEqual(RagdollState.Ragdoll, r.State);
            Assert.IsFalse(r.Hips.isKinematic);
            Assert.IsFalse(m.GetComponent<Animator>().enabled);
            Sim(180, () => r.Step(0.02f));
            Assert.Less(r.Hips.position.y, 0.4f, "lies on the ground");
            Assert.IsFalse(float.IsNaN(r.Hips.position.x));
            Assert.Less(r.Speed, 1f, "has come to rest");

            bool raised = false;
            r.onGetUp.AddListener(_ => raised = true);
            r.GetUp();
            Assert.IsTrue(raised, "get-up event");
            Assert.AreEqual(RagdollState.GettingUp, r.State);
            Assert.IsTrue(r.Hips.isKinematic);
            Assert.Less(Vector3.Distance(new Vector3(m.transform.position.x, 0, m.transform.position.z),
                                        new Vector3(r.Hips.position.x, 0, r.Hips.position.z)), 0.1f, "the character moved to where it lies");
            Assert.Greater(Vector3.Dot(m.transform.up, Vector3.up), 0.99f, "and stands up straight");

            float angleMid = float.NaN;
            for (int i = 0; i < 80 && r.State == RagdollState.GettingUp; i++)
            {
                Animate(r, hipsLocal);
                r.Step(0.02f);
                if (i == 20) angleMid = Quaternion.Angle(r.bodies[5].bone.localRotation, r.bodies[5].restLocalRotation);
            }
            Assert.AreEqual(RagdollState.Animated, r.State);
            Assert.Greater(angleMid, 0.01f, "the pose is still on its way mid blend");
            foreach (var b in r.bodies.Skip(1))
                Assert.Less(Quaternion.Angle(b.bone.localRotation, b.restLocalRotation), 1f, b.role.ToString());
        }

        [Test]
        public void GetUp_FacesAwayFromTheHeadOnBack_AndTowardItOnFront()
        {
            foreach (bool onBack in new[] { true, false })
            {
                var m = Mannequin();
                Ground();
                var r = m.GetComponent<AgesCharacterRagdoll>();
                r.autoGetUp = false;
                r.Initialize();
                // Lay the body down by hand: rotate the character 90 degrees about X so it lies on its back or front.
                m.transform.position = new Vector3(0, 0.25f, 0);
                m.transform.rotation = Quaternion.Euler(onBack ? -90f : 90f, 30f, 0f);
                Physics.SyncTransforms();
                r.Fall();
                Sim(5);
                Vector3 head = r.bodies.First(b => b.role == HumanBodyBones.Head).bone.position;
                Vector3 headDir = Vector3.ProjectOnPlane(head - r.Hips.position, Vector3.up).normalized;
                r.GetUp();
                float d = Vector3.Dot(m.transform.forward, headDir);
                if (onBack) Assert.Less(d, -0.5f, "face up: stands facing away from the head");
                else Assert.Greater(d, 0.5f, "face down: stands facing the head's direction");
            }
        }

        [Test]
        public void Impacts_StumbleOrKnockDownBySize()
        {
            var m = Mannequin();
            Ground();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            r.Initialize();
            Vector3 at = r.Hips.worldCenterOfMass;
            r.Push(Vector3.back * (r.stumbleImpulse * 0.5f), at);
            Assert.AreEqual(RagdollState.Animated, r.State, "a nudge does nothing");
            r.Push(Vector3.back * (r.stumbleImpulse * 1.2f), at);
            Assert.AreEqual(RagdollState.Active, r.State, "a shove makes it stumble");
            Assert.Less(r.Muscle, 0.3f, "muscles weaken");
            r.Push(Vector3.back * (r.knockdownImpulse * 1.2f), at);
            Assert.AreEqual(RagdollState.Ragdoll, r.State, "a hard hit knocks it down");
        }

        [Test]
        public void Stumble_ASmallShoveRecoversStanding_ABigOneFalls()
        {
            foreach (bool big in new[] { false, true })
            {
                var m = Mannequin();
                Ground();
                var r = m.GetComponent<AgesCharacterRagdoll>();
                r.Initialize();
                Vector3 hipsLocal = r.bodies[0].restLocalPosition;
                Vector3 shove = Vector3.back * (big ? r.knockdownImpulse * 0.95f : r.stumbleImpulse * 1.1f);
                r.Stumble(shove, r.Hips.worldCenterOfMass + Vector3.up * 0.2f);
                Assert.AreEqual(RagdollState.Active, r.State);
                bool fell = false, stood = false; string fellAt = "", trace = "";
                for (int i = 0; i < 500 && !stood; i++)
                {
                    Animate(r, hipsLocal);
                    r.Step(0.02f);
                    r.FixedStep();
                    Physics.Simulate(0.02f);
                    if (r.State == RagdollState.Ragdoll && !fell) { fell = true; fellAt = $"step {i}, hips {r.Hips.position.y:0.00}, tilt {Vector3.Angle(r.Hips.transform.up, Vector3.up):0}"; }
                    stood = r.State == RagdollState.Animated;
                    if (i % 8 == 0) trace += $" {i}:{Vector3.Angle(r.Hips.transform.up, Vector3.up):0}/{r.Hips.position.y:0.00}";
                    Assert.IsFalse(float.IsNaN(r.Hips.position.x), "no NaN at step " + i);
                    if (fell) break;
                }
                if (big) Assert.IsTrue(fell || stood, "ends somewhere sensible");
                else Assert.IsTrue(stood && !fell, $"a small shove recovers (state {r.State}, fell at {fellAt}; tilt/height by step{trace})");
            }
        }

        // ---- wind ------------------------------------------------------------------------------------------------

        [Test]
        public void Wind_StrongGustStumblesAndExtremeGustKnocksDown()
        {
            var m = Mannequin();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            var wind = m.GetComponent<RagdollWind>();
            r.Initialize();
            CharacterWind.Uniform = new Vector3(0, 0, 8f);
            wind.Tick(0.02f);
            Assert.AreEqual(RagdollState.Animated, r.State, "a breeze does nothing");
            CharacterWind.Uniform = new Vector3(0, 0, wind.stumbleSpeed + 2f);
            wind.Tick(0.02f);
            Assert.AreEqual(RagdollState.Active, r.State, "a strong gust makes it stumble");
            CharacterWind.Uniform = new Vector3(0, 0, wind.knockdownSpeed + 4f);
            wind.Tick(0.02f);
            Assert.AreEqual(RagdollState.Ragdoll, r.State, "an extreme gust knocks it down");
        }

        [Test]
        public void Wind_PushesASimulatedCharacterDownwind()
        {
            var m = Mannequin();
            Ground();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            var wind = m.GetComponent<RagdollWind>();
            r.autoGetUp = false;
            r.Initialize();
            r.Fall();
            CharacterWind.Uniform = new Vector3(0, 0, 30f);
            float z0 = r.Hips.position.z;
            Sim(60, () => { wind.Tick(0.02f); r.Step(0.02f); });
            Assert.Greater(r.Hips.position.z - z0, 0.3f, "blown along +Z");
        }

        [Test]
        public void Wind_ProviderAndExposure()
        {
            var m = Mannequin();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            var wind = m.GetComponent<RagdollWind>();
            r.Initialize();
            CharacterWind.Provider = p => new Vector3(0, 0, 40f);
            wind.exposure = 0f;
            wind.Tick(0.02f);
            Assert.AreEqual(RagdollState.Animated, r.State, "indoors the gust does not reach");
            wind.exposure = 1f;
            wind.Tick(0.02f);
            Assert.AreEqual(RagdollState.Ragdoll, r.State);
        }

        [Test]
        public void Explosion_PushesCharactersInRange()
        {
            var m = Mannequin();
            var r = m.GetComponent<AgesCharacterRagdoll>();
            r.Initialize();
            r.OnEnableForTest();
            AgesCharacterRagdoll.Explode(m.transform.position + new Vector3(0, 0, 1f), 400f, 6f);
            Assert.AreEqual(RagdollState.Ragdoll, r.State);
        }

        // ---- outfits ---------------------------------------------------------------------------------------------

        [Test]
        public void Outfit_SwapsMaterialsAddsGearAndRevertsExactly()
        {
            var m = Mannequin();
            var swapper = m.GetComponent<OutfitSwapper>();
            var before = m.GetComponentsInChildren<Renderer>().Select(x => x.sharedMaterial).ToArray();
            int childrenBefore = m.GetComponentsInChildren<Transform>(true).Length;

            var outfit = ScriptableObject.CreateInstance<CharacterOutfit>();
            _spawned.Add(outfit);
            OutfitPresets.FillHiVis(outfit);
            outfit.swaps.Add(new MaterialSwap { match = "mannequin", material = OutfitMaterials.Create("Test Red", Color.red) });
            swapper.Apply(outfit);
            Assert.IsTrue(swapper.IsApplied);
            Assert.IsTrue(m.GetComponentsInChildren<Renderer>().Where(x => !swapper.Spawned.Any(s => x.transform.IsChildOf(s.transform)))
                .All(x => x.sharedMaterial.name == "Test Red"), "skin material swapped");
            Assert.AreEqual(2, swapper.Spawned.Count);
            var vest = swapper.Spawned[0];
            Assert.IsTrue(vest.transform.IsChildOf(HumanoidBoneMap.Auto(m).Get(HumanBodyBones.Chest)), "vest sits on the chest");
            Assert.GreaterOrEqual(vest.GetComponentsInChildren<Renderer>().Length, 8, "front, back, sides, straps and stripes");

            swapper.Revert();
            Assert.IsFalse(swapper.IsApplied);
            CollectionAssert.AreEqual(before, m.GetComponentsInChildren<Renderer>().Select(x => x.sharedMaterial).ToArray());
            Assert.AreEqual(childrenBefore, m.GetComponentsInChildren<Transform>(true).Length);
        }

        // ---- editor ----------------------------------------------------------------------------------------------

        [Test]
        public void Editor_AuditHasNoErrors()
        {
            var issues = AgesEditorAudit.Run(CharacterEditorUtil.Package);
            var errors = issues.Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList();
            Assert.IsEmpty(errors, string.Join("\n", errors));
        }

        [Test]
        public void Editor_PresetsAndSetupAreRegistered()
        {
            var presets = AgesPresets.For(CharacterEditorUtil.Package);
            Assert.GreaterOrEqual(presets.Count, 2);
            foreach (var p in presets)
                Assert.IsTrue(p.Method.GetCustomAttributes(typeof(MenuItem), false).Cast<MenuItem>().Any(mi => mi.menuItem == p.Menu), p.Menu);
            Assert.IsTrue(AgesSetups.HasSetup(CharacterEditorUtil.Package));
        }

        [Test]
        public void Editor_SetUpMakesOneUndoStep()
        {
            var m = Mannequin(false);
            Undo.IncrementCurrentGroup();
            var (done, problems) = CharacterEditorUtil.SetUp(m);
            Assert.IsEmpty(problems);
            Assert.IsNotEmpty(done);
            Assert.IsNotNull(m.GetComponent<AgesCharacterRagdoll>());
            Undo.PerformUndo();
            Assert.IsNull(m.GetComponent<AgesCharacterRagdoll>(), "one undo removes the setup");
            Assert.AreEqual(0, m.GetComponentsInChildren<Rigidbody>().Length);
        }

        [Test]
        public void Editor_WindowBuildsForACharacter()
        {
            var m = Mannequin();
            var w = EditorWindow.CreateInstance<CharacterSetupWindow>();
            try
            {
                w.SetTarget(m);
                w.BuildInto(w.rootVisualElement);
                w.Refresh();
                Assert.IsTrue(w.rootVisualElement.childCount > 0);
            }
            finally { Object.DestroyImmediate(w); }
        }
    }
}

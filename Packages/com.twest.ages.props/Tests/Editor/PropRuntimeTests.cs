// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Props.Tests
{
    public sealed class PropRuntimeTests
    {
        [Test]
        public void HeavierMaterialsWeighMore()
        {
            var size = new Vector3(0.5f, 0.5f, 0.5f);
            Assert.Greater(PropPresets.EstimateMass(PropMaterialKind.Stone, size), PropPresets.EstimateMass(PropMaterialKind.Wood, size));
            Assert.Greater(PropPresets.EstimateMass(PropMaterialKind.Wood, size), PropPresets.EstimateMass(PropMaterialKind.Cardboard, size));
        }

        [Test]
        public void SizeClassesFollowTheLongestEdge()
        {
            Assert.AreEqual(PropSizeClass.Tiny, PropPresets.ClassOf(new Vector3(0.1f, 0.05f, 0.1f)));
            Assert.AreEqual(PropSizeClass.Medium, PropPresets.ClassOf(new Vector3(1f, 0.2f, 0.2f)));
            Assert.AreEqual(PropSizeClass.Huge, PropPresets.ClassOf(new Vector3(0.2f, 5f, 0.2f)));
            foreach (PropSizeClass c in System.Enum.GetValues(typeof(PropSizeClass)))
                Assert.AreEqual(c, PropPresets.ClassOf(PropPresets.NominalSize(c)), c.ToString());
        }

        [Test]
        public void WeightBandsAreOrdered()
        {
            Assert.AreEqual(PropWeightClass.Featherweight, PropPresets.WeightOf(0.3f));
            Assert.AreEqual(PropWeightClass.Light, PropPresets.WeightOf(5));
            Assert.AreEqual(PropWeightClass.Medium, PropPresets.WeightOf(30));
            Assert.AreEqual(PropWeightClass.Heavy, PropPresets.WeightOf(200));
            Assert.AreEqual(PropWeightClass.Immovable, PropPresets.WeightOf(1000));
        }

        [TestCase("Blue tarp", PropMaterialKind.Fabric)]
        [TestCase("garden_bin_02", PropMaterialKind.Plastic)]
        [TestCase("Window_Pane", PropMaterialKind.Glass)]
        [TestCase("OakPlank", PropMaterialKind.Wood)]
        [TestCase("TrashCan", PropMaterialKind.Metal)]
        public void MaterialIsGuessedFromTheName(string name, PropMaterialKind expected)
        {
            Assert.IsTrue(PropGuess.TryMaterial(name, out var kind));
            Assert.AreEqual(expected, kind);
        }

        [Test]
        public void ShortWordsMatchWholeWordsOnly()
        {
            Assert.IsFalse(PropGuess.TryMaterial("Scan_01", out _));
            Assert.IsFalse(PropGuess.TryMaterial("Carpet", out _));
        }

        [Test]
        public void GuessMarksHousesFixedAndLightCoversWindLiftable()
        {
            var house = PropGuess.Guess("House_A_Wall", null, new Vector3(6, 3, 0.3f));
            Assert.IsTrue(house.fixedInPlace);
            Assert.IsFalse(house.windLiftable);
            var tarp = PropGuess.Guess("Tarp", new[] { "tarp_blue" }, new Vector3(2, 0.02f, 3));
            Assert.AreEqual(PropMaterialKind.Fabric, tarp.material);
            Assert.IsTrue(tarp.windLiftable);
            Assert.IsFalse(tarp.fixedInPlace);
            var board = PropGuess.Guess("Window board", null, new Vector3(1.2f, 0.2f, 0.03f));
            Assert.IsTrue(board.breakable);
        }

        [Test]
        public void MaterialNamesBeatObjectNames()
        {
            var g = PropGuess.Guess("Thing", new[] { "M_Rubber_Black" }, Vector3.one * 0.4f);
            Assert.AreEqual(PropMaterialKind.Rubber, g.material);
            Assert.IsTrue(g.confident);
            Assert.IsFalse(PropGuess.Guess("Thing", null, Vector3.one).confident);
        }

        [Test]
        public void NoWindBelowTheThreshold()
        {
            Assert.AreEqual(Vector3.zero, PropWindMath.Force(new Vector3(3, 0, 0), Vector3.zero, 1f, 1f, 0.3f, 4f));
        }

        [Test]
        public void WindPushesAlongItsDirectionAndLiftsWhenStrong()
        {
            var weak = PropWindMath.Force(new Vector3(6, 0, 0), Vector3.zero, 1f, 1f, 0.3f, 4f);
            var strong = PropWindMath.Force(new Vector3(20, 0, 0), Vector3.zero, 1f, 1f, 0.3f, 4f);
            Assert.Greater(weak.x, 0f);
            Assert.Greater(strong.x, weak.x);
            Assert.Greater(strong.y, 0f, "lift");
            Assert.AreEqual(0f, strong.z, 1e-5f);
        }

        [Test]
        public void MovingWithTheWindReducesTheForce()
        {
            var still = PropWindMath.Force(new Vector3(12, 0, 0), Vector3.zero, 1f, 1f, 0f, 4f);
            var moving = PropWindMath.Force(new Vector3(12, 0, 0), new Vector3(8, 0, 0), 1f, 1f, 0f, 1f);
            Assert.Less(moving.x, still.x);
        }

        [Test]
        public void SlideAndLiftSpeedsScaleWithMass()
        {
            Assert.Greater(PropWindMath.SlideSpeed(40, 0.5f, 1, 0.5f), PropWindMath.SlideSpeed(10, 0.5f, 1, 0.5f));
            Assert.Greater(PropWindMath.LiftSpeed(40, 0.5f, 0.3f), PropWindMath.LiftSpeed(10, 0.5f, 0.3f));
            Assert.AreEqual(float.PositiveInfinity, PropWindMath.LiftSpeed(10, 0.5f, 0f));
        }

        [Test]
        public void SourceThenFallback()
        {
            var oldSource = PropWind.Source; var oldFallback = PropWind.Fallback;
            try
            {
                PropWind.Source = null;
                PropWind.Fallback = new Vector3(1, 2, 3);
                Assert.AreEqual(new Vector3(1, 2, 3), PropWind.At(Vector3.zero));
                PropWind.Source = (Vector3 p, out Vector3 v) => { v = new Vector3(9, 0, 0); return true; };
                Assert.AreEqual(new Vector3(9, 0, 0), PropWind.At(Vector3.zero));
                PropWind.Source = (Vector3 p, out Vector3 v) => { v = default; return false; };
                Assert.AreEqual(new Vector3(1, 2, 3), PropWind.At(Vector3.zero));
            }
            finally { PropWind.Source = oldSource; PropWind.Fallback = oldFallback; }
        }

        [Test]
        public void NamesMatchKeywordsAndAreDeterministic()
        {
            var list = PropNameList.Builtin;
            Assert.AreEqual("the Hendersons' hot tub", list.Pick("Hot_Tub_01", 5));
            Assert.AreEqual(list.Pick("mystery", 11), list.Pick("mystery", 11));
            var used = new HashSet<string>();
            var names = Enumerable.Range(0, 8).Select(i => list.Pick("zzz", i, used)).ToList();
            Assert.AreEqual(names.Count, names.Distinct().Count(), "names are not repeated while others remain");
        }

        [Test]
        public void EmptyNameListGivesNull()
        {
            var list = ScriptableObject.CreateInstance<PropNameList>();
            list.entries.Clear();
            try { Assert.IsNull(list.Pick("x", 1)); }
            finally { Object.DestroyImmediate(list); }
        }

        GameObject Cube(string name, Vector3 scale)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name; go.transform.localScale = scale;
            return go;
        }

        [Test]
        public void ApplySetsMassAndAddsComponents()
        {
            var go = Cube("Crate", new Vector3(0.5f, 0.5f, 0.5f));
            try
            {
                var tag = go.AddComponent<PropTag>();
                tag.material = PropMaterialKind.Wood;
                tag.windLiftable = true;
                tag.breakable = true;
                tag.Apply();
                var body = go.GetComponent<Rigidbody>();
                Assert.IsNotNull(body);
                Assert.AreEqual(tag.Mass, body.mass, 1e-4f);
                Assert.AreEqual(0.5f * 0.5f * 0.5f * 600f * 0.55f, tag.Mass, 0.01f);
                Assert.IsNotNull(go.GetComponent<PropWindLift>());
                Assert.IsNotNull(go.GetComponent<PropBreakable>());
                Assert.IsNotNull(go.GetComponent<Collider>().sharedMaterial);
                tag.windLiftable = false;
                tag.Apply();
                Assert.IsFalse(go.GetComponent<PropWindLift>().enabled);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void FixedPropsAreKinematicAndNeverLift()
        {
            var go = Cube("Wall", Vector3.one);
            try
            {
                var tag = go.AddComponent<PropTag>();
                tag.fixedInPlace = true;
                tag.windLiftable = true;
                tag.Apply();
                Assert.IsNull(go.GetComponent<PropWindLift>());
                Assert.AreEqual(PropWeightClass.Immovable, tag.Weight);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void MassOverrideWins()
        {
            var go = Cube("x", Vector3.one);
            try
            {
                var tag = go.AddComponent<PropTag>();
                tag.overrideMass = true; tag.massKg = 123f;
                Assert.AreEqual(123f, tag.Mass);
                Assert.AreEqual("x", tag.DisplayName);
                tag.displayName = "the Hendersons' hot tub";
                Assert.AreEqual("the Hendersons' hot tub", tag.DisplayName);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void ImpactBreakReleasesAndRaisesTheEvent()
        {
            var go = Cube("Pane", Vector3.one);
            try
            {
                var body = go.AddComponent<Rigidbody>();
                body.isKinematic = true;
                var brk = go.AddComponent<PropBreakable>();
                float got = -1;
                brk.Broken += (_, f) => got = f;
                brk.Break(Vector3.zero, 12f);
                Assert.IsTrue(brk.IsBroken);
                Assert.AreEqual(12f, got);
                Assert.IsFalse(body.isKinematic);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void JointLimitsAreSetOnEveryJoint()
        {
            var frame = Cube("frame", Vector3.one);
            var board = Cube("board", Vector3.one);
            try
            {
                frame.AddComponent<Rigidbody>().isKinematic = true;
                board.AddComponent<Rigidbody>();
                var j = board.AddComponent<FixedJoint>();
                j.connectedBody = frame.GetComponent<Rigidbody>();
                var brk = board.AddComponent<PropBreakable>();
                brk.mode = PropBreakMode.Joint;
                brk.jointBreakForce = 77f;
                brk.jointBreakTorque = 55f;
                Assert.AreEqual(1, brk.ApplyJointLimits());
                Assert.AreEqual(77f, j.breakForce);
                Assert.AreEqual(55f, j.breakTorque);
                brk.Break(Vector3.zero, 5f);
                Assert.IsTrue(brk.IsBroken);
            }
            finally { Object.DestroyImmediate(frame); Object.DestroyImmediate(board); }
        }

        [Test]
        public void FitToScalesWithMass()
        {
            var light = Cube("l", Vector3.one * 0.3f);
            var heavy = Cube("h", Vector3.one * 1.5f);
            try
            {
                var a = light.AddComponent<PropTag>(); a.material = PropMaterialKind.Wood;
                var b = heavy.AddComponent<PropTag>(); b.material = PropMaterialKind.Wood;
                var wa = light.AddComponent<PropWindLift>(); wa.FitTo(a);
                var wb = heavy.AddComponent<PropWindLift>(); wb.FitTo(b);
                Assert.Greater(wb.maxForce, wa.maxForce);
                var ba = light.AddComponent<PropBreakable>(); ba.FitTo(a);
                var bb = heavy.AddComponent<PropBreakable>(); bb.FitTo(b);
                Assert.Greater(bb.jointBreakForce, ba.jointBreakForce);
            }
            finally { Object.DestroyImmediate(light); Object.DestroyImmediate(heavy); }
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using Ages.Storm.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Storm.Tests
{
    public class StormEditorTests
    {
        [SetUp]
        public void SetUp() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        [TearDown]
        public void TearDown()
        {
            StormPreview.Stop();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        }

        [Test]
        public void EditorAuditFindsNoErrors()
        {
            var issues = AgesEditorAudit.Run(StormEditorKit.Package);
            Assert.IsEmpty(issues.Where(i => i.Severity == AgesSeverity.Error).Select(i => i.Message).ToList());
        }

        [Test]
        public void WindowOpensBuildsAndCloses()
        {
            var d = StormEditorKit.AddStorm(StormType.Hurricane);
            var w = EditorWindow.GetWindow<StormDirectorWindow>();
            try
            {
                w.Refresh();
                Assert.AreEqual(d, w.Director);
                StormPreview.Scrub(d, 100f);
                w.Refresh();
                Assert.IsTrue(StormPreview.IsActive);
            }
            finally { w.Close(); }
        }

        [Test]
        public void AddStormMakesDirectorTimelineAndDriversInOneUndoStep()
        {
            var d = StormEditorKit.AddStorm(StormType.Thunderstorm);
            Assert.IsNotNull(d);
            Assert.IsNotNull(d.timeline);
            Assert.IsTrue(AssetDatabase.Contains(d.timeline));
            StringAssert.StartsWith("Assets/AGES/Storm Director/", AssetDatabase.GetAssetPath(d.timeline), "generated files go under AgesPaths");
            Assert.IsNotNull(d.GetComponent<StormPrecipitationDriver>());
            Assert.IsNotNull(d.GetComponent<StormLightningDriver>());
            Assert.IsNotNull(d.GetComponent<StormPrecipitationDriver>().material, "a saved drop material is assigned");
            Undo.PerformUndo();
            Assert.IsNull(Object.FindAnyObjectByType<StormDirector>());
        }

        [Test]
        public void AddingAnotherStormReusesTheDirector()
        {
            var a = StormEditorKit.AddStorm(StormType.Thunderstorm);
            var b = StormEditorKit.AddStorm(StormType.Hurricane);
            Assert.AreSame(a, b);
            Assert.AreEqual(StormType.Hurricane, b.timeline.stormType);
            Assert.AreEqual(1, Object.FindObjectsByType<StormDirector>(FindObjectsSortMode.None).Length);
            Assert.AreEqual(1, Object.FindObjectsByType<StormPrecipitationDriver>(FindObjectsSortMode.None).Length);
        }

        [Test]
        public void InspectorsBuildForEveryStormType()
        {
            var d = StormEditorKit.AddStorm(StormType.Flood);
            d.gameObject.AddComponent<StormWaterDriver>();
            foreach (Object o in new Object[] { d, d.timeline }.Concat(d.GetComponents<StormDriver>()))
            {
                var e = UnityEditor.Editor.CreateEditor(o);
                try { Assert.IsNotNull(e.CreateInspectorGUI(), o.GetType().Name); }
                finally { Object.DestroyImmediate(e); }
            }
        }

        [Test]
        public void InspectorEditsTwoTimelinesAtOnce()
        {
            var a = StormPresets.Create(StormType.Gale, 1);
            var b = StormPresets.Create(StormType.Hail, 2);
            var e = UnityEditor.Editor.CreateEditor(new Object[] { a, b });
            try
            {
                Assert.IsNotNull(e.CreateInspectorGUI());
                var so = new SerializedObject(new Object[] { a, b });
                var seed = so.FindProperty("seed");
                Assert.IsTrue(seed.hasMultipleDifferentValues);
                seed.intValue = 77;
                so.ApplyModifiedProperties();
                Assert.AreEqual(77, a.seed);
                Assert.AreEqual(77, b.seed);
            }
            finally { Object.DestroyImmediate(e); Object.DestroyImmediate(a); Object.DestroyImmediate(b); }
        }

        [Test]
        public void TheInspectorOffersFixesForAnEmptyDirector()
        {
            var go = new GameObject("Empty");
            var d = go.AddComponent<StormDirector>();
            var e = (StormDirectorEditor)UnityEditor.Editor.CreateEditor(d, typeof(StormDirectorEditor));
            try
            {
                var root = e.CreateInspectorGUI();
                Assert.IsNotNull(root);
                var list = root.Q<IssueList>();
                Assert.IsNotNull(list);
            }
            finally { Object.DestroyImmediate(e); Object.DestroyImmediate(go); }
        }

        [Test]
        public void SetupStepIsPendingThenDone()
        {
            var steps = new StormSystemSetup().Steps().ToList();
            Assert.AreEqual(1, steps.Count);
            Assert.IsFalse(steps[0].IsDone());
            steps[0].Apply();
            Assert.IsTrue(steps[0].IsDone());
        }

        [Test]
        public void SixStormPresetsAreRegisteredWithMenuItems()
        {
            var presets = AgesPresets.For(StormEditorKit.Package);
            CollectionAssert.AreEqual(new[] { "Thunderstorm", "Gale", "Hail", "Ice storm", "Flood", "Hurricane" }, presets.Select(p => p.Name).ToList());
            foreach (var p in presets) Assert.AreEqual($"GameObject/AGES/Storm Director/{p.Name}", p.Menu);
        }

        [Test]
        public void PreviewPutsTheSceneBackBeforeSaving()
        {
            var d = StormEditorKit.AddStorm(StormType.Flood);
            var plane = new GameObject("Flood plane");
            var w = d.gameObject.AddComponent<StormWaterDriver>();
            w.floodObjects = new[] { plane.transform };
            StormPreview.Scrub(d, d.timeline.PhaseStart(2) + 60f);
            Assert.Greater(plane.transform.position.y, 0.5f);
            StormPreview.Stop();
            Assert.AreEqual(0f, plane.transform.position.y, 1e-5f);
            Assert.IsFalse(d.IsPreviewing);
        }

        [Test]
        public void TimelineValidationOffersAFixForNoPhases()
        {
            var tl = ScriptableObject.CreateInstance<StormTimeline>();
            try
            {
                Assert.AreEqual(1, tl.Problems().Count());
                StormPresets.Fill(tl, StormType.Thunderstorm);
                Assert.IsEmpty(tl.Problems().ToList());
            }
            finally { Object.DestroyImmediate(tl); }
        }
    }
}

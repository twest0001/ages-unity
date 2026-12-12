// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Envq;
using Ages.Samples.AbilityArena;
using Ages.Samples.EnvQueries;
using Ages.Samples.Hair;
using Ages.Samples.Nav;
using Ages.Terrain;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.TestTools;

namespace Ages.Samples.PackageSamples
{
    /// <summary>
    /// Each package sample's "Create Sample Scene" command (the one the Hub Samples button runs) builds a
    /// scene with the sample's components and logs no error.
    /// </summary>
    public class PackageSampleSceneTests
    {
        // The commands stop at the "save changes?" question when the open scene is modified, so each test starts clean.
        [SetUp]
        public void CleanScene() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        static bool Run(string menu)
        {
            LogAssert.ignoreFailingMessages = false;
            return EditorApplication.ExecuteMenuItem(menu);
        }

        [Test]
        public void EnvQuerySampleHasArenaAgentsAndWorld()
        {
            Assert.IsTrue(Run("Tools/AGES/Environment Queries/Create Sample Scene"));
            Assert.IsNotNull(Object.FindFirstObjectByType<AgesQueryWorld>());
            Assert.IsNotNull(Object.FindFirstObjectByType<SampleAgent>());
            Assert.AreEqual(2, Object.FindObjectsByType<AgesQueryEntity>(FindObjectsSortMode.None).Length);
            Assert.Greater(Object.FindFirstObjectByType<SampleArena>().transform.childCount, 0);
            Assert.IsTrue(SceneManager.GetActiveScene().path.StartsWith(Ages.EditorKit.AgesPaths.Root), "scene saved under the AGES folder");
        }

        [Test]
        public void NavSampleBuildsItsYardWhenPlayStarts()
        {
            Assert.IsTrue(Run("Tools/AGES/Navigation/Create Sample Scene"));
            var demo = Object.FindFirstObjectByType<NavDemo>();
            Assert.IsNotNull(demo);
            Assert.IsTrue(demo.buildOnStart);
            Assert.IsNotNull(Camera.main);
        }

        [Test]
        public void HairSampleHasTheDemo()
        {
            Assert.IsTrue(Run("Tools/AGES/Hair/Create Sample Scene"));
            Assert.IsNotNull(Object.FindFirstObjectByType<HairDemo>());
        }

        [Test]
        public void TerrainSampleIsCentredAndSampleable()
        {
            Assert.IsTrue(Run("Tools/AGES/Terrain/Create Sample Scene"));
            var terrain = Object.FindFirstObjectByType<AgesTerrainComponent>();
            Assert.IsNotNull(terrain);
            Assert.IsTrue(terrain.IsCreated, "native terrain created");
            Assert.Less(terrain.transform.position.x, -30f);
            Assert.AreEqual(3, terrain.Asset.LayerCount);
            Assert.IsTrue(AssetDatabase.Contains(terrain.Asset.layers[0].albedo), "layer textures stored in the asset");
            Assert.IsTrue(terrain.TrySample(new Vector3(0f, 0f, 0f), out _), "the centre is inside the terrain");
        }

        [Test]
        public void TerrainMenuCentresAFreshTerrain()
        {
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            Assert.IsTrue(EditorApplication.ExecuteMenuItem("GameObject/AGES/Terrain/Terrain"));
            var terrain = Object.FindFirstObjectByType<AgesTerrainComponent>();
            Assert.IsNotNull(terrain);
            var size = (terrain.Asset.GridX - 1) * terrain.Asset.spacing;
            Assert.AreEqual(-size / 2f, terrain.transform.position.x, 0.01f);
        }

        [Test]
        public void AbilityArenaSampleBuildsItsScene()
        {
            Assert.IsTrue(Run("Tools/AGES/Ability/Create Sample Scene"));
            Assert.Greater(SceneManager.GetActiveScene().rootCount, 2);
            Assert.IsNotNull(Object.FindFirstObjectByType<ArenaFight>());
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Props.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Props.Tests
{
    public sealed class PropEditorTests
    {
        const string Folder = "Assets/_PropTaggerTest";

        [TearDown] public void TearDown() { if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder); }

        [Test]
        public void PlanGuessesFromNameAndMaterial()
        {
            var tarp = GameObject.CreatePrimitive(PrimitiveType.Quad); tarp.name = "Tarp";
            var bin = GameObject.CreatePrimitive(PrimitiveType.Cube); bin.name = "garden bin";
            try
            {
                var rows = PropBatch.Plan(new[] { tarp, bin });
                Assert.AreEqual(PropMaterialKind.Fabric, rows[0].material);
                Assert.AreEqual(PropMaterialKind.Plastic, rows[1].material);
                Assert.IsTrue(rows.All(r => r.confident));
            }
            finally { Object.DestroyImmediate(tarp); Object.DestroyImmediate(bin); }
        }

        [Test]
        public void ApplyTagsSceneObjectsAsOneUndoStep()
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube); go.name = "Plastic Chair";
            try
            {
                var rows = PropBatch.Plan(new[] { go });
                var options = new PropBatchOptions { seed = 4 };
                PropBatch.AssignNames(rows, options);
                Assert.AreEqual("the good lawn chair", rows[0].displayName);
                Assert.AreEqual(1, PropBatch.Apply(rows, options));
                var tag = go.GetComponent<PropTag>();
                Assert.IsNotNull(tag);
                Assert.AreEqual("the good lawn chair", tag.displayName);
                Assert.IsNotNull(go.GetComponent<Rigidbody>());
                Undo.PerformUndo();
                Assert.IsNull(go.GetComponent<PropTag>(), "one Undo removes the tag");
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void ExistingNamesAreKept()
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            try
            {
                go.AddComponent<PropTag>().displayName = "mine";
                var rows = PropBatch.Plan(new[] { go });
                PropBatch.AssignNames(rows, new PropBatchOptions());
                Assert.AreEqual("mine", rows[0].displayName);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void FolderBatchTagsPrefabsAndSavesThem()
        {
            AssetDatabase.CreateFolder("Assets", "_PropTaggerTest");
            var a = GameObject.CreatePrimitive(PrimitiveType.Cube); a.name = "Wood Crate";
            var b = GameObject.CreatePrimitive(PrimitiveType.Cube); b.name = "House Wall"; b.transform.localScale = new Vector3(6, 3, 0.3f);
            PrefabUtility.SaveAsPrefabAsset(a, Folder + "/Crate.prefab");
            PrefabUtility.SaveAsPrefabAsset(b, Folder + "/Wall.prefab");
            Object.DestroyImmediate(a); Object.DestroyImmediate(b);

            var rows = PropBatch.PlanFolders(new[] { Folder });
            Assert.AreEqual(2, rows.Count);
            PropBatch.AssignNames(rows, new PropBatchOptions());
            Assert.AreEqual(2, PropBatch.Apply(rows, new PropBatchOptions()));

            var crate = AssetDatabase.LoadAssetAtPath<GameObject>(Folder + "/Crate.prefab");
            var wall = AssetDatabase.LoadAssetAtPath<GameObject>(Folder + "/Wall.prefab");
            Assert.IsNotNull(crate.GetComponent<PropTag>());
            Assert.IsNotNull(crate.GetComponent<Rigidbody>());
            Assert.AreEqual(PropMaterialKind.Wood, crate.GetComponent<PropTag>().material);
            Assert.IsTrue(wall.GetComponent<PropTag>().fixedInPlace);
            Assert.IsNull(wall.GetComponent<PropWindLift>());
        }

        [Test]
        public void ExcludedRowsAreSkipped()
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            try
            {
                var rows = PropBatch.Plan(new[] { go });
                rows[0].include = false;
                Assert.AreEqual(0, PropBatch.Apply(rows, new PropBatchOptions()));
                Assert.IsNull(go.GetComponent<PropTag>());
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void PresetsBuildWorkingProps()
        {
            PropMenus.WindLiftableCrate();
            var crate = Selection.activeGameObject;
            Assert.IsNotNull(crate.GetComponent<PropWindLift>());
            Object.DestroyImmediate(crate);

            PropMenus.NailedBoard();
            var board = Selection.activeGameObject;
            try
            {
                var joint = board.GetComponent<FixedJoint>();
                Assert.IsNotNull(joint);
                Assert.IsNotNull(joint.connectedBody);
                Assert.Greater(joint.breakForce, 0f);
                Assert.Less(joint.breakForce, float.PositiveInfinity);
            }
            finally
            {
                Object.DestroyImmediate(board.GetComponent<FixedJoint>().connectedBody.gameObject);
                Object.DestroyImmediate(board);
            }
        }

    }
}

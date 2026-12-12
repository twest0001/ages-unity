// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using Ages.Physics.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Physics.Tests
{
    public sealed class ConvertSceneTests
    {
        GameObject _box;

        [TearDown]
        public void TearDown()
        {
            if (_box != null) Object.DestroyImmediate(_box);
        }

        [Test]
        public void ConvertOpenScenesAddsAgesPhysicsAndIsOneUndoStep()
        {
            _box = new GameObject("PhysX box", typeof(Rigidbody), typeof(BoxCollider));
            Undo.IncrementCurrentGroup();
            var report = PhysicsConvert.RunOpenScenes(true);
            Assert.GreaterOrEqual(report.bodies, 1);
            Assert.IsNotNull(_box.GetComponent<AgesBody>());
            Assert.IsNotNull(_box.GetComponent<AgesBoxCollider>());
            Assert.IsFalse(_box.GetComponent<BoxCollider>().enabled, "the PhysX collider is switched off");
            Undo.PerformUndo();
            Assert.IsNull(_box.GetComponent<AgesBody>());
            Assert.IsTrue(_box.GetComponent<BoxCollider>().enabled);
        }

        [Test]
        public void CookedGeometryGoesUnderTheSharedAgesFolderNotTheAssetsRoot()
        {
            StringAssert.StartsWith(AgesPaths.Root + "/", PhysicsCooking.Folder);
            StringAssert.EndsWith("/Physics", PhysicsCooking.Folder);
        }
    }
}

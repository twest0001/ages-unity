// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Wind.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Tests
{
    public sealed class CookOnImportTests
    {
        const string Folder = "Assets/AGES/WindCookTests";
        WindSpecies _species;

        [SetUp]
        public void SetUp()
        {
            Ages.EditorKit.AgesPaths.Ensure(Folder);
            var mesh = new Mesh { name = "Blade" };
            mesh.vertices = new[] { new Vector3(-0.1f, 0, 0), new Vector3(0.1f, 0, 0), new Vector3(0.05f, 1, 0), new Vector3(-0.05f, 1, 0),
                                    new Vector3(0, 2, 0) };
            mesh.uv = new[] { Vector2.zero, Vector2.right, Vector2.one, Vector2.up, Vector2.one };
            mesh.triangles = new[] { 0, 1, 2, 0, 2, 3, 3, 2, 4 };
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            AssetDatabase.CreateAsset(mesh, Folder + "/Blade.asset");
            _species = ScriptableObject.CreateInstance<WindSpecies>();
            _species.grassMesh = mesh;
            AssetDatabase.CreateAsset(_species, Folder + "/Species.asset");
        }

        [TearDown]
        public void TearDown()
        {
            if (AssetDatabase.IsValidFolder(Folder)) AssetDatabase.DeleteAsset(Folder);
        }

        [Test]
        public void ASpeciesWithASourceIsCookedOnceAndAgainOnlyWhenItsInputsChange()
        {
            Assert.IsTrue(WindSpeciesCooker.IsStale(_species));
            Assert.IsTrue(WindCookOnImport.CookIfNeeded(_species));
            Assert.IsTrue(_species.IsCooked, _species.cookStatus);
            Assert.IsFalse(WindSpeciesCooker.IsStale(_species));
            Assert.IsFalse(WindCookOnImport.CookIfNeeded(_species), "an up to date species is not cooked again");

            _species.grassBones = 6;
            Assert.IsTrue(WindSpeciesCooker.IsStale(_species), "changing the bone count makes the cook stale");
        }

        [Test]
        public void ASpeciesWithoutASourceIsNotStale() =>
            Assert.IsFalse(WindSpeciesCooker.IsStale(ScriptableObject.CreateInstance<WindSpecies>()));

        [Test]
        public void CookOnImportCanBeTurnedOffPerSpecies()
        {
            _species.cookOnImport = false;
            Assert.IsFalse(WindCookOnImport.CookIfNeeded(_species));
            Assert.IsFalse(_species.IsCooked);
        }
    }
}

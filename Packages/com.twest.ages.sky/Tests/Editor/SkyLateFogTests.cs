// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using Ages.Sky.Editor;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Sky.Tests
{
    /// <summary>Materials drawn after the fog composite are found unless their shader applies AgesSkyFog.hlsl.</summary>
    public sealed class SkyLateFogTests
    {
        readonly List<Object> _made = new List<Object>();
        string _dir;

        [TearDown]
        public void CleanUp()
        {
            foreach (var o in _made) if (o != null) Object.DestroyImmediate(o);
            _made.Clear();
            if (_dir != null && Directory.Exists(_dir)) Directory.Delete(_dir, true);
            _dir = null;
        }

        Material Make(int queue)
        {
            var shader = Shader.Find("Universal Render Pipeline/Unlit");
            Assume.That(shader != null, "URP is installed");
            var m = new Material(shader) { name = "T_late_" + queue, renderQueue = queue };
            _made.Add(m);
            return m;
        }

        [Test]
        public void TransparentsWithoutTheFogAreFound()
        {
            Assert.IsNotNull(SkyLateFogCheck.Problem(Make(3000)), "a URP transparent never applies the AGES fog");
            Assert.IsNotNull(SkyLateFogCheck.Problem(Make(SkyLateFogCheck.FirstLateQueue)), "the first queue past opaque");
            Assert.IsNull(SkyLateFogCheck.Problem(Make(2000)), "opaques are fogged by the composite");
            Assert.IsNull(SkyLateFogCheck.Problem(Make(2500)));
        }

        [Test]
        public void SceneRenderersAreCheckedOncePerMaterial()
        {
            var late = Make(3000);
            for (int i = 0; i < 2; i++)
            {
                var go = GameObject.CreatePrimitive(PrimitiveType.Quad);
                _made.Add(go);
                go.GetComponent<Renderer>().sharedMaterial = late;
            }
            var opaque = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _made.Add(opaque);
            opaque.GetComponent<Renderer>().sharedMaterial = Make(2000);
            var found = SkyLateFogCheck.Find(Object.FindObjectsByType<Renderer>(FindObjectsInactive.Exclude));
            Assert.AreEqual(1, found.FindAll(f => f.Material == late).Count);
            Assert.IsFalse(found.Exists(f => f.Material.renderQueue == 2000));
        }

        [Test]
        public void ShaderSourceIsReadThroughItsIncludes()
        {
            Assert.IsTrue(SkyLateFogCheck.TextUsesSkyFog(
                "#include \"Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl\"\ncolor.rgb = AgesSkyApplyFog(color.rgb, p);", null, new HashSet<string>()));
            Assert.IsFalse(SkyLateFogCheck.TextUsesSkyFog("#include \"Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl\"", null, new HashSet<string>()));

            _dir = Path.Combine(Path.GetTempPath(), "ages-late-fog-" + System.Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(_dir);
            File.WriteAllText(Path.Combine(_dir, "Lit.hlsl"), "float3 Shade(float3 c, float3 p) { return AgesSkyApplyFog(c, p); }");
            File.WriteAllText(Path.Combine(_dir, "Plain.hlsl"), "float3 Shade(float3 c) { return c; }");
            Assert.IsTrue(SkyLateFogCheck.TextUsesSkyFog("#include \"Lit.hlsl\"", _dir, new HashSet<string>()), "through a local include");
            Assert.IsFalse(SkyLateFogCheck.TextUsesSkyFog("#include \"Plain.hlsl\"\n#include \"Missing.hlsl\"", _dir, new HashSet<string>()));
        }

        [Test]
        public void AgesVfxSpritesApplyTheFog()
        {
            var shader = Shader.Find("AGES/VFX/Sprite");
            Assume.That(shader != null, "AGES VFX is installed");
            var m = new Material(shader) { renderQueue = 3000 };
            _made.Add(m);
            Assert.IsNull(SkyLateFogCheck.Problem(m));
        }
    }
}

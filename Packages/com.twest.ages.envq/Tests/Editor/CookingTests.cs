// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using NUnit.Framework;
using UnityEngine;
using D = Ages.Envq.AgesEnvqDefsH;

namespace Ages.Envq.Tests
{
    /// <summary>The cooked template layout. None of these needs the native library.</summary>
    public sealed class CookingTests
    {
        static CookedTemplate Cook(params EnvqOption[] options) =>
            TemplateCooker.Cook("test", new List<EnvqOption>(options), 0);

        [Test]
        public void OptionsIndexTheirGeneratorsAndTests()
        {
            var c = Cook(new EnvqOption("a", new SimpleGridGenerator(), new DistanceTest(), new DistanceTest()),
                         new EnvqOption("b", new CurrentLocationGenerator(), new DistanceTest { enabled = false }, new DotTest()));
            Assert.AreEqual(2, c.options.Length);
            Assert.AreEqual(0u, c.options[0].first_test);
            Assert.AreEqual(2u, c.options[0].test_count);
            Assert.AreEqual(2u, c.options[1].first_test);
            Assert.AreEqual(1u, c.options[1].test_count, "a disabled test is not cooked");
            Assert.AreEqual(D.AGES_ENVQ_GEN_CURRENT_LOCATION, c.generators[(int)c.options[1].generator].kind);
        }

        [Test]
        public void CompositeChildrenAreContiguous()
        {
            var inner = new CompositeGenerator();
            inner.children.Add(new SimpleGridGenerator());
            inner.children.Add(new ConeGenerator());
            var outer = new CompositeGenerator();
            outer.children.Add(inner);
            outer.children.Add(new DonutGenerator());
            var c = Cook(new EnvqOption("a", outer), new EnvqOption("b", new SimpleGridGenerator()));
            foreach (var g in c.generators)
                if (g.kind == D.AGES_ENVQ_GEN_COMPOSITE)
                {
                    Assert.AreEqual(2u, g.child_count);
                    Assert.LessOrEqual(g.first_child + g.child_count, (uint)c.generators.Length);
                }
            var root = c.generators[(int)c.options[0].generator];
            Assert.AreEqual(D.AGES_ENVQ_GEN_COMPOSITE, c.generators[(int)root.first_child].kind);
            Assert.AreEqual(D.AGES_ENVQ_GEN_DONUT, c.generators[(int)root.first_child + 1].kind);
        }

        [Test]
        public void AnglesBecomeRadiansAndParametersAreRecorded()
        {
            var cone = new ConeGenerator { coneAngle = EnvqFloat.Param("spread"), angleStep = 90f };
            var c = Cook(new EnvqOption("a", cone));
            uint spread = AgesCore.NameId("spread");
            Assert.AreEqual(spread, c.generators[0].v_1.param);
            Assert.IsTrue(c.angleParams.Contains(spread));
            Assert.AreEqual("spread", c.parameters[spread]);
            Assert.AreEqual(Mathf.PI / 2f, c.generators[0].v_2.value, 1e-5f);
        }

        [Test]
        public void BoolTestsFilterByMatch()
        {
            var trace = new TraceTest { filterType = EnvqFilterType.Range };
            var c = Cook(new EnvqOption("a", new SimpleGridGenerator(), trace));
            Assert.AreEqual(D.AGES_ENVQ_FILTER_MATCH, c.tests[0].filter_type);
        }

        [Test]
        public void TagQueryBlobLayout()
        {
            var blob = TemplateCooker.TagQuery(new[] { "a", "b" }, null, new[] { "a" });
            uint U32(int at) => BitConverter.ToUInt32(blob, at);
            Assert.AreEqual((byte)'A', blob[0]);
            Assert.AreEqual((byte)'Q', blob[3]);
            Assert.AreEqual(1u, U32(4));
            uint tokens = U32(8), tags = U32(12);
            Assert.AreEqual(2u, tags, "a repeated tag is listed once");
            Assert.AreEqual((uint)blob.Length, U32(16));
            Assert.AreEqual(24 + (((int)tokens + 3) & ~3) + (int)tags * 4, blob.Length);
            // version, has root, all-expressions(2), all-tags(2: 0 1), no-tags(1: 0)
            CollectionAssert.AreEqual(new byte[] { 0, 1, 5, 2, 2, 2, 0, 1, 3, 1, 0 },
                new ArraySegment<byte>(blob, 24, (int)tokens));
        }

        [Test]
        public void SenseSettingsCookDegreesAndLoseRadius()
        {
            var s = ScriptableObject.CreateInstance<AgesSenseSettings>();
            s.sightRadius = 20f;
            s.loseSightRadius = 10f;
            s.peripheralVisionHalfAngle = 45f;
            var c = s.Cook();
            Assert.AreEqual(20f, c.senses_0.lose_range, "the lose radius is never inside the sight radius");
            Assert.AreEqual(Mathf.PI / 4f, c.senses_0.peripheral_half_angle, 1e-5f);
            Assert.AreEqual((uint)AgesAffiliation.Enemies, c.senses_1.affiliation);
            UnityEngine.Object.DestroyImmediate(s);
        }

        [Test]
        public void ValidationFlagsWrongItemType()
        {
            var q = ScriptableObject.CreateInstance<AgesEnvQuery>();
            q.options.Add(new EnvqOption("a", new SimpleGridGenerator(), new TagsTest()));
            var issues = EditorTools.QueryAssetEditor.Problems(q);
            Assert.IsNotEmpty(issues);
            UnityEngine.Object.DestroyImmediate(q);
        }
    }
}

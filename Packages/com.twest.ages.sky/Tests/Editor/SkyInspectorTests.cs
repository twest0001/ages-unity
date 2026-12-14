// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Labels = Ages.Sky.Editor.SkyLabels;

namespace Ages.Sky.Tests
{
    public class SkyInspectorTests
    {
        static readonly Type[] SettingsTypes =
        {
            typeof(SkyAtmosphereSettings), typeof(SkyHeightFogSettings), typeof(SkyCloudSettings), typeof(SkyCloudModelSettings),
            typeof(SkyLightSettings), typeof(SkyFogVolumeSettings), typeof(SkyQualitySettings), typeof(SkyFogBoundarySettings),
        };

        static System.Collections.Generic.IEnumerable<FieldInfo> Fields() =>
            SettingsTypes.SelectMany(t => t.GetFields(BindingFlags.Instance | BindingFlags.Public));

        [Test]
        public void EveryLongLabelHasAShortOneAndNoShortLabelIsLong()
        {
            foreach (var f in Fields())
            {
                var shown = ObjectNames.NicifyVariableName(f.Name);
                var shortLabel = Labels.For(f.Name);
                if (shown.Length > Labels.MaxLength)
                    Assert.IsNotNull(shortLabel, $"{f.DeclaringType.Name}.{f.Name} shows \"{shown}\", which is cut off in the inspector");
                if (shortLabel != null)
                    Assert.LessOrEqual(shortLabel.Length, Labels.MaxLength, $"short label of {f.Name}");
            }
        }

        [Test]
        public void EveryShortLabelNamesARealField()
        {
            var names = Fields().Select(f => f.Name).ToHashSet();
            foreach (var n in Labels.Fields)
                Assert.IsTrue(names.Contains(n), $"short label for unknown field {n}");
        }

        [Test]
        public void EveryFlagsFieldIsShownAsToggles()
        {
            foreach (var f in Fields().Where(f => f.FieldType.IsEnum && f.FieldType.GetCustomAttribute<FlagsAttribute>() != null))
                Assert.IsNotNull(f.GetCustomAttribute<AgesFlagsAttribute>(), $"{f.DeclaringType.Name}.{f.Name} is a flags enum without [AgesFlags]");
        }

        [Test]
        public void CloudFlagsListsFourNamedToggles()
        {
            var e = AgesFlagsDrawer.Entries(typeof(CloudFlags));
            Assert.AreEqual(4, e.Count);
            Assert.IsTrue(e.All(x => x.Label.Length > 0 && x.Tooltip.Length > 0));
        }

        [Test]
        public void CloudInspectorDoesNotClaimCloudsAreMissing()
        {
            var text = System.IO.File.ReadAllText("Packages/com.twest.ages.sky/Editor/Inspectors/SkyInspectors.cs");
            StringAssert.DoesNotContain("does not draw volumetric clouds", text);
        }

        [Test]
        public void CloudAerialPerspectiveDistancesDefaultToZeroLikeTheOriginal()
        {
            var c = new SkyCloudSettings();
            Assert.IsTrue(SkySystem.Defaults(c));
            Assert.AreEqual(0f, c.apRayleighStartDistanceKm);
            Assert.AreEqual(0f, c.apRayleighFadeDistanceKm);
            Assert.AreEqual(0f, c.apMieStartDistanceKm);
            Assert.AreEqual(0f, c.apMieFadeDistanceKm);
        }
    }
}

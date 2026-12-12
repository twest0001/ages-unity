// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using System.Reflection;
using NUnit.Framework;
using UnityEditor;

namespace Ages.EditorKit.Tests
{
    /// <summary>The preset registry: every [AgesPreset] has a matching GameObject > AGES menu item, and names do not clash.</summary>
    public sealed class PresetRegistryTests
    {
        [Test]
        public void EveryPresetHasItsMenuItem()
        {
            foreach (var e in AgesPresets.All())
            {
                var item = e.Method.GetCustomAttributes<MenuItem>().FirstOrDefault();
                Assert.NotNull(item, $"{e.System} / {e.Name} has no [MenuItem]");
                Assert.AreEqual(e.Menu, item.menuItem, $"{e.System} / {e.Name}: menu path");
            }
        }

        [Test]
        public void NamesAreUniquePerPackage()
        {
            foreach (var group in AgesPresets.All().GroupBy(e => e.Package))
                Assert.AreEqual(group.Count(), group.Select(e => e.Name).Distinct().Count(), group.Key + " has two presets with one name");
        }

        [Test]
        public void EveryPresetHasADescription()
        {
            foreach (var e in AgesPresets.All()) Assert.IsNotEmpty(e.Description ?? "", $"{e.System} / {e.Name} needs a description");
        }
    }
}

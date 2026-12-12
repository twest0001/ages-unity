// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Nav.Editor.Tests
{
    /// <summary>Checks that need no native library.</summary>
    public unsafe class NavManagedTests
    {
        [Test]
        public void GeneratedStructsHaveTheHeaderSizes()
        {
            foreach (var (name, type, size) in AgesNavH.Structs)
                if (size != 0) Assert.AreEqual(size, UnsafeUtility.SizeOf(type), name);
        }

        [Test]
        public void FilterExcludesAndCostsByAreaName()
        {
            var table = ScriptableObject.CreateInstance<NavAreaTable>();
            table.areas.Add(new NavAreaTable.Area { name = "mud", cost = 4f });
            table.areas.Add(new NavAreaTable.Area { name = "lava", cost = 0f });
            var filter = ScriptableObject.CreateInstance<NavQueryFilter>();
            filter.areaTable = table;
            filter.excluded = new[] { "lava" };

            var f = filter.ToFilter();

            Assert.AreEqual(4f, f.cost[2]);
            Assert.AreEqual(1f, f.cost[3], "costs are at least 1");
            Assert.AreEqual(0ul, f.include_areas & (1ul << 3));
            Assert.AreNotEqual(0ul, f.include_areas & (1ul << 2));
            Assert.AreEqual(0ul, f.include_areas & 1ul, "area 0 is never walkable");
            Object.DestroyImmediate(filter);
            Object.DestroyImmediate(table);
        }

        [Test]
        public void SettingsAreInRadians()
        {
            var type = ScriptableObject.CreateInstance<NavAgentType>();
            Assert.AreEqual(45f * Mathf.Deg2Rad, type.ToSettings().agent_max_slope, 1e-6f);
            Object.DestroyImmediate(type);
        }
    }
}

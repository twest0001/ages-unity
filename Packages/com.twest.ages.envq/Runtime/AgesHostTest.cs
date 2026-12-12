// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>
    /// A per-item test written in C#. Create a subclass, make an asset of it and
    /// assign it to a Host test in a query. Evaluate runs on the main thread.
    /// </summary>
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/EnvQuery.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public abstract class AgesHostTest : ScriptableObject
    {
        /// <summary>True: the test passes or fails an item. False: it returns a number.</summary>
        public virtual bool ReturnsBool => false;

        /// <summary>
        /// The result for one item: 1 or 0 for a bool test, else the value.
        /// `entity` is null for point items. Return false to skip the item.
        /// </summary>
        public abstract bool Evaluate(Vector3 position, AgesQueryEntity entity, out float value);

        /// <summary>The id in templates and host requests.</summary>
        public uint Id => AgesCore.NameId(name);

        static readonly Dictionary<uint, AgesHostTest> s_ById = new Dictionary<uint, AgesHostTest>();

        internal static void Register(AgesHostTest test) => s_ById[test.Id] = test;

        internal static AgesHostTest Find(uint id) => s_ById.TryGetValue(id, out var t) && t != null ? t : null;
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>The smart-object view of the shared <see cref="TagRegistry"/>.</summary>
    public static class TagRegistryExtensions
    {
        /// <summary>Definitions with every parent before its children, as tags_define requires.</summary>
        public static AgesSobjTagDef[] Definitions(this TagRegistry registry)
        {
            var known = new Dictionary<string, TagRegistry.Tag>();
            foreach (var t in registry.tags)
                if (!string.IsNullOrEmpty(t.name)) known[t.name] = t;
            var result = new List<AgesSobjTagDef>();
            var done = new HashSet<string>();
            var open = new HashSet<string>();

            void Add(string name)
            {
                if (done.Contains(name)) return;
                if (!open.Add(name)) throw new InvalidOperationException($"tag '{name}' is its own ancestor");
                string parent = known.TryGetValue(name, out var tag) ? tag.parent : "";
                if (!string.IsNullOrEmpty(parent)) Add(parent);
                done.Add(name);
                result.Add(new AgesSobjTagDef
                {
                    id = AgesCore.TagId(name),
                    parent_id = string.IsNullOrEmpty(parent) ? 0 : AgesCore.TagId(parent),
                });
            }
            foreach (var t in registry.tags)
                if (!string.IsNullOrEmpty(t.name)) Add(t.name);
            return result.ToArray();
        }
    }

}

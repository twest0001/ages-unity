// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;

namespace Ages.Cameras.Editor
{
    /// <summary>What is wrong with a set: names that point nowhere, then the library's own cook.</summary>
    public static class CameraSetChecks
    {
        public static List<string> Check(AgesCameraSet set)
        {
            var problems = new List<string>();
            var rigs = set.rigs.Select(r => r.name).ToList();
            var main = new HashSet<string>(set.rigs.Where(r => r.layer == RigLayer.Main).Select(r => r.name));
            foreach (var duplicate in rigs.GroupBy(n => n).Where(g => g.Count() > 1))
                problems.Add($"Two rigs are called '{duplicate.Key}': rename one.");
            if (!string.IsNullOrEmpty(set.defaultRig) && !main.Contains(set.defaultRig))
                problems.Add($"Default rig '{set.defaultRig}' is not a Main layer rig.");
            foreach (var rule in set.rules)
                if (!main.Contains(rule.rig ?? ""))
                    problems.Add($"A rule names '{rule.rig}', which is not a Main layer rig.");
            var transitions = set.sharedTransitions
                .Concat(set.rigs.SelectMany(r => r.enterTransitions.Concat(r.exitTransitions)));
            foreach (var t in transitions)
                foreach (var name in new[] { t.fromRig, t.toRig })
                    if (!string.IsNullOrEmpty(name) && !rigs.Contains(name))
                        problems.Add($"A transition names the unknown rig '{name}'.");
            foreach (var rig in set.rigs)
                if (rig.nodes.Any(n => n == null))
                    problems.Add($"Rig '{rig.name}' has an empty node slot: remove it and use Add node.");
            if (problems.Count > 0) return problems;
            try { set.Cook(); }
            catch (Exception e) { problems.Add($"Cooking failed: {e.Message}"); }
            return problems;
        }
    }
}

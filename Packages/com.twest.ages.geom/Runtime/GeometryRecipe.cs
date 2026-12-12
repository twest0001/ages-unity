// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>An ordered list of mesh operations, used by the tools window, import rules and code.</summary>
    [CreateAssetMenu(menuName = "AGES/Geometry Processing/Recipe", fileName = "GeometryRecipe")]
    [Icon("Packages/com.twest.ages.geom/Editor/Icons/GeometryRecipe.png")]
    [HelpURL(GeometryDocs.Url)]
    public sealed class GeometryRecipe : ScriptableObject
    {
        [Tooltip("Operations run in order, each on the result of the one before.")]
        [SerializeReference] public List<GeometryStep> steps = new List<GeometryStep>();

        /// <summary>
        /// Runs every enabled step on this thread, stopping at the first that fails. Each
        /// step is transactional; a failure leaves the result of the steps before it.
        /// </summary>
        public GeometryReport Apply(AgesMesh mesh, bool parallel = true)
        {
            var total = new GeometryReport { Operation = name };
            foreach (var step in steps)
            {
                if (step == null || step.disabled) continue;
                var report = step.Apply(mesh, parallel);
                total.Warnings |= report.Warnings;
                if (report.Succeeded) continue;
                report.Warnings = total.Warnings;
                report.Operation = $"{name}: {step.Title}";
                return report;
            }
            return total;
        }
    }
}

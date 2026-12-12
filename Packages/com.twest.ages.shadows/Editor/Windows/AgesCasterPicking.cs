// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// From a caster line of the library's dump to the scene object that casts: the
// line names an instance range, the record there holds the transform and bounds.
using System.Collections.Generic;
using System.Text.RegularExpressions;
using Unity.Collections;
using UnityEngine;

namespace Ages.Shadows.Editor
{
    public static class AgesCasterPicking
    {
        static readonly Regex s_Line = new Regex(@"^caster (\d+) instances (\d+)\+(\d+) ", RegexOptions.CultureInvariant);

        public static bool TryParse(string line, out int caster, out int first, out int count)
        {
            caster = first = count = 0;
            var m = s_Line.Match(line ?? "");
            return m.Success && int.TryParse(m.Groups[1].Value, out caster) && int.TryParse(m.Groups[2].Value, out first)
                   && int.TryParse(m.Groups[3].Value, out count);
        }

        /// <summary>The renderer behind the first valid record of the range, or null.</summary>
        public static Component Find(NativeArray<AgesVsmGpuInstance> records, int first, int count)
        {
            for (int i = first; i < first + count && i < records.Length; i++)
            {
                var record = records[i];
                if ((record.flags & AgesVsmH.AGES_VSM_INSTANCE_VALID) != 0) return Find(record);
            }
            return null;
        }

        static unsafe Component Find(AgesVsmGpuInstance record)
        {
            var matrix = Matrix4x4.identity;
            for (int row = 0; row < 3; row++)
                for (int col = 0; col < 4; col++)
                    matrix[row, col] = record.local_to_world[row * 4 + col];
            var centre = matrix.MultiplyPoint3x4(new Vector3(record.local_bounds_center[0], record.local_bounds_center[1],
                                                             record.local_bounds_center[2]));

            // Same transform first; the bounds centre tells apart renderers that share one,
            // and finds statically batched ones (the record has the batch's transform).
            Component best = null;
            float bestScore = float.MaxValue;
            foreach (var (component, transform, boundsCentre) in Candidates())
            {
                float off = 0;
                for (int i = 0; i < 16; i++) off += Mathf.Abs(transform[i] - matrix[i]);
                float apart = boundsCentre.HasValue ? Vector3.Distance(boundsCentre.Value, centre) : 0;
                bool same = off < 1e-2f;
                if (!same && !(boundsCentre.HasValue && apart < 0.05f)) continue;
                float score = (same ? 0 : 1000) + apart;
                if (score >= bestScore) continue;
                best = component;
                bestScore = score;
            }
            return best;
        }

        static IEnumerable<(Component, Matrix4x4, Vector3?)> Candidates()
        {
            foreach (var r in Object.FindObjectsByType<Renderer>())
                yield return (r, r.localToWorldMatrix, r.bounds.center);
            // Virtual geometry draws without a Renderer; by name, so this assembly needs no reference.
            foreach (var b in Object.FindObjectsByType<MonoBehaviour>())
                if (b.GetType().Name == "VirtualGeometryRenderer")
                    yield return (b, b.transform.localToWorldMatrix, null);
        }
    }
}

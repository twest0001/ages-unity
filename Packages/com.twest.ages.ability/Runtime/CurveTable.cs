// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Named curves over level. Row names are unique across every table in a project.</summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Curve Table")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/CurveTable.png")]
    public sealed class CurveTable : AbilityAsset
    {
        [Serializable]
        public struct Row
        {
            [Tooltip("Row name that effects use to look up this curve.")]
            public string name;
            [Tooltip("Curve that maps an input, such as level, to an output value.")]
            public AnimationCurve curve;
        }

        public List<Row> rows = new List<Row>();

        public override int Kind => AgesAbilityH.AGES_AB_ASSET_CURVES;

        public bool Has(string row) => rows.Any(r => r.name == row);

        protected override unsafe byte[] CookBlob()
        {
            var cookedRows = new List<AgesAbCurveRow>();
            var keys = new List<AgesAbCurveKey>();
            var seen = new HashSet<uint>();
            foreach (var row in rows.OrderBy(r => AgesCore.NameId(r.name)))
            {
                if (string.IsNullOrEmpty(row.name)) throw new InvalidOperationException($"rows[{rows.IndexOf(row)}].name: a curve row has no name");
                uint id = AgesCore.NameId(row.name);
                if (!seen.Add(id)) throw new InvalidOperationException($"rows[{rows.LastIndexOf(row)}].name: row '{row.name}' is listed twice");
                if (row.curve == null || row.curve.length == 0) throw new InvalidOperationException($"rows[{rows.IndexOf(row)}].curve: row '{row.name}' has no keys");
                var cooked = CurveKeys.Cook(row.curve);
                cookedRows.Add(new AgesAbCurveRow { row_id = id, key_begin = (uint)keys.Count, key_count = (uint)cooked.Count });
                keys.AddRange(cooked);
            }
            var writer = new BlobWriter(sizeof(AgesAbCurveTable));
            var table = new AgesAbCurveTable { rows = writer.Add(cookedRows), keys = writer.Add(keys) };
            return writer.Finish(ref table, Kind, AgesAbilityH.AGES_AB_CURVES_VERSION, Id);
        }
    }
}

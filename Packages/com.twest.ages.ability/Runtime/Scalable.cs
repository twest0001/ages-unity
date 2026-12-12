// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>A number, optionally multiplied by a curve row evaluated at the level.</summary>
    [Serializable]
    public struct Scalable
    {
        [Tooltip("Base value; may be scaled by a curve at the actor's level.")]
        public float value;
        [Tooltip("Optional: the table that holds the row below.")]
        public CurveTable table;
        [Tooltip("Optional curve row; the result is value × row(level).")]
        public string row;

        public Scalable(float value)
        {
            this.value = value;
            table = null;
            row = "";
        }

        public static implicit operator Scalable(float v) => new Scalable(v);

        public AgesAbScalable Cook()
        {
            if (table != null && !string.IsNullOrEmpty(row) && !table.Has(row))
                throw new InvalidOperationException($"curve table '{table.name}' has no row '{row}'");
            return new AgesAbScalable { value = value, curve_row = string.IsNullOrEmpty(row) ? 0 : AgesCore.NameId(row) };
        }

        public void Dependencies(ICollection<AbilityAsset> into)
        {
            if (table != null) into.Add(table);
        }
    }
}

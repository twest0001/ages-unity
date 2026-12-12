// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Shows a string field (or each element of a string array/list) as an AGES tag
    /// picker: hierarchical, searchable, unknown tags flagged inline.
    /// </summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class AgesTagAttribute : PropertyAttribute
    {
        /// <summary>Only tags under this root are offered (e.g. "Cue"). Null: every tag.</summary>
        public readonly string Root;
        public AgesTagAttribute(string root = null) => Root = root;
    }

    /// <summary>Shows a unit suffix ("m", "°", "ms") after a number or vector field.</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class AgesUnitAttribute : PropertyAttribute
    {
        public readonly string Unit;

        // Unity draws a field with the lowest-ordered attribute that has a drawer; ahead of
        // [Min] and [Range], whose limits AgesUnit's drawer applies itself.
        public AgesUnitAttribute(string unit)
        {
            Unit = unit;
            order = -1;
        }
    }
}

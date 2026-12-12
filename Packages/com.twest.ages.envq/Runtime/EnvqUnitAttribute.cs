// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.Envq
{
    /// <summary>
    /// The unit of a query value. A plain attribute, so that the value's own
    /// drawer shows it (the editor kit's AgesUnit only fits float and int fields).
    /// </summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class EnvqUnitAttribute : Attribute
    {
        public readonly string Unit;
        public EnvqUnitAttribute(string unit) => Unit = unit;
    }
}

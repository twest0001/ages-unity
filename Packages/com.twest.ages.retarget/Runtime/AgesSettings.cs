// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Authoring-side settings. Each class mirrors one native settings struct field
// for field (camelCase here, snake_case there); the cooker copies them by name.
using System;
using UnityEngine;

namespace Ages.Retarget
{
    public enum AgesSide
    {
        Target,
        Source,
        /// <summary>The skeleton a pin op's Copy From Skeleton names.</summary>
        CopyFrom,
    }

    /// <summary>A string naming something in a rig; the inspector offers the names to pick.</summary>
    public abstract class AgesNameAttribute : PropertyAttribute
    {
        public readonly AgesSide side;
        protected AgesNameAttribute(AgesSide side) : base(applyToCollection: false) => this.side = side;
    }

    /// <summary>A bone name; cooked to its index in that side's skeleton.</summary>
    public sealed class AgesBoneAttribute : AgesNameAttribute
    {
        public AgesBoneAttribute(AgesSide side = AgesSide.Target) : base(side) { }
    }

    /// <summary>An IK goal name of the rig; cooked to its index.</summary>
    public sealed class AgesGoalAttribute : AgesNameAttribute
    {
        public AgesGoalAttribute() : base(AgesSide.Target) { }
    }

    /// <summary>A chain name of the rig on that side.</summary>
    public sealed class AgesChainAttribute : AgesNameAttribute
    {
        public AgesChainAttribute(AgesSide side = AgesSide.Target) : base(side) { }
    }

    /// <summary>A retarget pose name of that side.</summary>
    public sealed class AgesPoseAttribute : AgesNameAttribute
    {
        public AgesPoseAttribute(AgesSide side = AgesSide.Target) : base(side) { }
    }

    /// <summary>An animation curve name; cooked to its name id.</summary>
    public sealed class AgesCurveAttribute : PropertyAttribute { }

    /// <summary>Edited in degrees, cooked in radians.</summary>
    public sealed class AgesDegreesAttribute : PropertyAttribute { }

    /// <summary>The native count field of this list, when it is not the singular + "_count".</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class AgesCountAttribute : Attribute
    {
        public readonly string field;
        public AgesCountAttribute(string field) => this.field = field;
    }

    /// <summary>A transform offset: translation in metres, rotation in degrees.</summary>
    [Serializable]
    public struct AgesOffset
    {
        [Tooltip("Position offset in meters.")]
        public Vector3 position;
        [Tooltip("Rotation offset in degrees.")]
        public Vector3 rotation;
        [Tooltip("Scale multiplier on each axis; 1 keeps the size.")]
        public Vector3 scale;

        public static AgesOffset Identity => new AgesOffset { scale = Vector3.one };
    }

    /// <summary>
    /// Settings that cook to a native struct. Vector3 fields of per-axis values
    /// are x = right, y = up, z = forward.
    /// </summary>
    [Serializable]
    public abstract class AgesSettings
    {
        /// <summary>The generated native struct these settings fill.</summary>
        public abstract Type NativeType { get; }
    }
}

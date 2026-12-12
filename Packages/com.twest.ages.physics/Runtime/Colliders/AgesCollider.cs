// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// A shape of an AGES body. On the same GameObject as an AgesBody (or on a child of
    /// one) it moves with that body; with no body above it, it is static level geometry.
    /// Unity's own physics does not see it.
    /// </summary>
    public abstract class AgesCollider : MonoBehaviour, IShapeSource
    {
        [Tooltip("Surface and density. None: the library default (friction 0.5, restitution 0.1).")]
        public AgesPhysicsMaterial material;
        [Tooltip("Collision preset from the collision settings. Empty: the layer's preset, else the default for the body type.")]
        public string preset = "";
        [Tooltip("Detects overlaps and reports them, but never pushes (a trigger).")]
        public bool isTrigger;
        [Tooltip("Takes part in simulation contacts.")] public bool simulate = true;
        [Tooltip("Visible to AGES scene queries.")] public bool queryable = true;
        [Tooltip("Report contact begin and end for pairs involving this shape.")] public bool contactEvents = true;
        [Tooltip("Counts toward the body's mass and inertia.")] public bool contributesMass = true;
        [Tooltip("Center of the shape in the local space of this object, in meters.")]
        public Vector3 center;

        internal PhysBody Record;

        Component IShapeSource.Owner => this;
        void IShapeSource.AppendShapes(ShapeBuilder builder) => AppendShapes(builder);

        /// <summary>The body this shape belongs to, or null for static level geometry.</summary>
        public AgesBody Body => Record?.Body;

        internal abstract void AppendShapes(ShapeBuilder builder);

        internal ShapeStyle Style(ShapeBuilder builder)
        {
            var style = new ShapeStyle
            {
                Filter = builder.Filter(preset, gameObject.layer),
                Material = material != null ? material.Register() : 0,
            };
            if (isTrigger)
                style.Flags = AgesPhysH.AGES_PHYS_SHAPE_PROBE;
            else if (simulate)
                style.Flags = AgesPhysH.AGES_PHYS_SHAPE_SIM;
            if (queryable) style.Flags |= AgesPhysH.AGES_PHYS_SHAPE_QUERY;
            if (contactEvents && !isTrigger) style.Flags |= AgesPhysH.AGES_PHYS_SHAPE_NOTIFY;
            if (!contributesMass || isTrigger) style.Flags |= AgesPhysH.AGES_PHYS_SHAPE_NO_MASS;
            if (TryGetComponent<AgesSurface>(out var surface))
            {
                if (surface.noStepUp) style.Flags |= AgesPhysH.AGES_PHYS_SHAPE_NO_STEP_UP;
                if (surface.overrideWalkableSlope)
                {
                    style.Flags |= AgesPhysH.AGES_PHYS_SHAPE_SLOPE_OVERRIDE;
                    style.WalkableSlopeCos = Mathf.Cos(surface.walkableSlope * Mathf.Deg2Rad);
                }
            }
            return style;
        }

        /// <summary>Call after changing the shape from code.</summary>
        public void Refresh() => Record?.World.MarkDirty(Record);

        protected virtual void OnEnable()
        {
            if (Application.isPlaying) AgesPhysicsWorld.Attach(this);
        }

        protected virtual void OnDisable() => Record?.World.Detach(this);

        protected virtual void OnValidate() => Refresh();
    }
}

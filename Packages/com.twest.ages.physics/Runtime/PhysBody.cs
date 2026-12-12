// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// One native body and what feeds it: an AgesBody, a collider with no body (static
    /// level geometry), or a mirrored Unity collider.
    /// </summary>
    internal sealed class PhysBody
    {
        public AgesPhysicsWorld World;
        public AgesBody Body;                    // null for static geometry and mirrors
        public Transform Transform;              // the body frame
        public readonly List<IShapeSource> Sources = new List<IShapeSource>();
        public IShapeSource[] ShapeOwners = System.Array.Empty<IShapeSource>(); // shape index -> source
        public AgesPhysBody Handle;
        public int Type = AgesPhysH.AGES_PHYS_BODY_STATIC;
        public int Slot = -1;                    // index in the pose arrays
        public int Depth;                        // > 0: below another AGES body in the hierarchy
        public bool Pending;                     // waiting to be created
        public bool Dirty;                       // shapes need rebuilding
        public bool Removed;

        public bool Created => Handle.id != 0;
        public bool Dynamic => Type == AgesPhysH.AGES_PHYS_BODY_DYNAMIC;

        public Component ShapeOwner(uint index) =>
            index < ShapeOwners.Length && ShapeOwners[index] != null ? ShapeOwners[index].Owner : null;
    }
}

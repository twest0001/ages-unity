// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.Physics
{
    /// <summary>
    /// On a component: AgesPhysXMirror leaves the PhysX colliders on this GameObject
    /// and its children alone (a destructible's own collider would trap its debris).
    /// </summary>
    public interface IAgesPhysXMirrorSkip { }
}

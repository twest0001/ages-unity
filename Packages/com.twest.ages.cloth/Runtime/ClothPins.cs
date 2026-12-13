// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>What a runtime pin is doing after the last simulated frame.</summary>
    public enum ClothPinStatus
    {
        /// <summary>The pin is switched off (or not yet simulated).</summary>
        Off,
        /// <summary>The pin holds its particle.</summary>
        Holding,
        /// <summary>The pin let go this frame: its force passed its break force.</summary>
        Broke,
        /// <summary>The pin let go earlier and was not re-armed, or its particle is gone after a LOD change.</summary>
        Released,
        /// <summary>The particle is fixed by the cloth asset's painted max distance: the pin has no effect.</summary>
        Kinematic,
    }

    /// <summary>The state of one runtime pin after the last simulated frame.</summary>
    public struct ClothPinState
    {
        /// <summary>Mean force the pin put on the cloth over the last step, world space, newtons (with metres as the unit). Whatever holds the pin feels the opposite.</summary>
        public Vector3 force;
        /// <summary>Largest force of one substep of the last step, newtons.</summary>
        public float peakForce;
        /// <summary>The pinned particle's world position after the last step.</summary>
        public Vector3 position;
        public ClothPinStatus status;
        public bool IsHolding => status == ClothPinStatus.Holding;
    }

    /// <summary>A pin that let go because its force passed its break force.</summary>
    public struct ClothPinBreak
    {
        public int pin;
        public int particle;
        /// <summary>The force (on the cloth) that broke it, newtons.</summary>
        public Vector3 force;
        public Vector3 position;
    }

    /// <summary>One torn edge of the simulation mesh.</summary>
    public struct ClothTear
    {
        /// <summary>The edge's two simulation particles (active LOD).</summary>
        public int a, b;
        /// <summary>Simulation triangles removed with it; -1 when absent or already torn.</summary>
        public int triangle0, triangle1;
        /// <summary>Length over rest length when it tore; 0 when it was torn by <see cref="AgesCloth.TearEdges"/>.</summary>
        public float stretch;
        /// <summary>World position of the edge's middle when the tear was reported.</summary>
        public Vector3 position;
    }

    /// <summary>One runtime pin as the component keeps it.</summary>
    sealed class ClothPinSlot
    {
        public bool used;
        public int particle;
        public Vector3 target;
        public float strength = 1, maxDistance, breakForce;
        public Transform follow;
        public Rigidbody body;
        public Vector3 local;
        public bool pullBody;
        public bool teleport, rearm;   // sent once with the next push
        public ClothPinState state;

        public Vector3 CurrentTarget()
        {
            if (body) return body.transform.TransformPoint(local);
            if (follow) return follow.TransformPoint(local);
            return target;
        }
    }
}

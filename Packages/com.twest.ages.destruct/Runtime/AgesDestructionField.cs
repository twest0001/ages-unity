// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Destruct
{
    /// <summary>A radial blast: strain that breaks, then an impulse on what came loose.</summary>
    [AddComponentMenu("AGES/Destruction/AGES Destruction Field")]
    public sealed class AgesDestructionField : MonoBehaviour
    {
        [Min(0)] public float radius = 3;
        [Min(0), Tooltip("Strain at the centre, N·s.")] public float strain = 100000;
        [Tooltip("Impulse at the centre, N·s. 0: none.")] public float impulse = 50;
        public bool fireOnEnable;

        void OnEnable()
        {
            if (fireOnEnable && Application.isPlaying) Fire();
        }

        [ContextMenu("Fire")]
        public void Fire()
        {
            var centre = transform.position.ToAges();
            foreach (var world in AgesDestructionWorld.Worlds)
            {
                world.ApplyField(AgesDestructH.AGES_DESTRUCT_TARGET_STRAIN, new[]
                {
                    new AgesDestructFieldNode
                    {
                        type = AgesDestructH.AGES_DESTRUCT_FIELD_RADIAL_FALLOFF,
                        child_a = -1, child_b = -1,
                        position = centre, radius = radius,
                        magnitude = strain, min_range = 0, max_range = 1,
                        falloff = AgesDestructH.AGES_DESTRUCT_FALLOFF_LINEAR,
                    },
                });
                if (impulse <= 0) continue;
                var w = world;
                float r = radius, push = impulse;
                world.AfterNextStep(() => w.ApplyField(AgesDestructH.AGES_DESTRUCT_TARGET_LINEAR_IMPULSE, Blast(centre, r, push)));
            }
        }

        // Outward vector times a radial falloff mask.
        static AgesDestructFieldNode[] Blast(AgesVec3 centre, float radius, float impulse) => new[]
        {
            new AgesDestructFieldNode
            {
                type = AgesDestructH.AGES_DESTRUCT_FIELD_RADIAL_FALLOFF,
                child_a = -1, child_b = -1,
                position = centre, radius = radius,
                magnitude = 1, min_range = 0, max_range = 1,
                falloff = AgesDestructH.AGES_DESTRUCT_FALLOFF_LINEAR,
            },
            new AgesDestructFieldNode
            {
                type = AgesDestructH.AGES_DESTRUCT_FIELD_RADIAL_VECTOR,
                child_a = -1, child_b = -1,
                position = centre, magnitude = impulse,
            },
            new AgesDestructFieldNode
            {
                type = AgesDestructH.AGES_DESTRUCT_FIELD_CULL,
                op = AgesDestructH.AGES_DESTRUCT_CULL_OUTSIDE,
                child_a = 1, child_b = 0,
            },
        };

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1f, 0.55f, 0.2f);
            Gizmos.DrawWireSphere(transform.position, radius);
        }
    }
}

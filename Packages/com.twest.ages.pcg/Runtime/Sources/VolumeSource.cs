// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>An oriented box: an area to include or to cut out.</summary>
    [AddComponentMenu("AGES/Procedural Graph/Volume Source")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/VolumeSource.png")]
    public sealed unsafe class VolumeSource : ProceduralSource
    {
        [AgesUnit("m")] public Vector3 size = new Vector3(10, 10, 10);
        [Tooltip("Density falloff towards the faces; 1 is a hard box.")]
        [Range(0, 1)] public float steepness = 1;

        public override void Push(PushContext context)
        {
            var s = transform.lossyScale;
            var desc = new AgesPcgVolumeDesc
            {
                size = (uint)sizeof(AgesPcgVolumeDesc),
                version = AgesPcgH.AGES_PCG_VOLUME_DESC_VERSION,
                half_extents = new AgesPcgDvec3
                {
                    x = Mathf.Abs(size.x * s.x) * 0.5,
                    y = Mathf.Abs(size.y * s.y) * 0.5,
                    z = Mathf.Abs(size.z * s.z) * 0.5,
                },
                steepness = steepness,
            };
            context.Set(AgesPcgH.AGES_PCG_SOURCE_VOLUME, &desc,
                        context.Transform(transform.position, transform.rotation, Vector3.one));
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1, 0.6f, 0.2f, 1);
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.DrawWireCube(Vector3.zero, size);
        }
    }
}

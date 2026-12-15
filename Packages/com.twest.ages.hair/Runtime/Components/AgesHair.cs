// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections;
using UnityEngine;

namespace Ages.Hair.Components
{
    /// <summary>One groom simulated on this object. Put it on the mesh renderer the binding was built for.</summary>
    [AddComponentMenu("AGES/Hair/Hair")]
    [ExecuteAlways]
    [UnityEngine.Icon("Packages/com.twest.ages.hair/Editor/Icons/AgesHairComponent.png")]
    public sealed class AgesHair : MonoBehaviour
    {
        [Tooltip("Groom that supplies the strands.")]
        public AgesHairGroom groom;
        [Tooltip("Optional: without it the groom moves rigidly with this object.")]
        public AgesHairBinding binding;
        [Tooltip("Optional: the library defaults otherwise.")]
        public AgesHairPhysics physics;
        [Tooltip("Wind velocity in meters per second that pushes the strands.")]
        public Vector3 wind;
        [Tooltip("Above 0 drops strands at a larger screen size; below 0 keeps them longer.")]
        [Range(-1f, 4f)] public float lodBias;
        [Tooltip("Draw the guide strands in the Scene view.")]
        public bool drawGuides;
        [Tooltip("Strand material (shader AGES/Hair/Strands); the default one if empty.")]
        public Material material;

        // Owned by AgesHairWorld.
        internal AgesHairInstance Instance;
        internal byte[] GroomBlob, BindingBlob;
        internal string PhysicsJson;
        internal NativeArray<AgesHairGpuGuideDelta> Deltas;
        internal NativeArray<Vector3> RootVertices;
        internal HairSkin Skin;
        internal GraphicsBuffer DeltaBuffer;
        internal HairRenderer Renderer;
        internal int PointsPerGuide;
        internal AgesHairLod Lod;
        internal bool ResetRequested = true;

        /// <summary>Guide displacements of the last frame, for renderers.</summary>
        public GraphicsBuffer GuideDeltaBuffer => DeltaBuffer;

        /// <summary>The ambient light probe the strands are lit by, when the owner gives one (the same probe as the head it grows from, so hair and
        /// scalp share their ambient); otherwise the scene's blended light probes.</summary>
        public void SetLightProbe(UnityEngine.Rendering.SphericalHarmonicsL2 probe) { LightProbe = probe; HasLightProbe = true; }

        /// <summary>Back to the scene's blended light probes.</summary>
        public void ClearLightProbe() => HasLightProbe = false;

        internal UnityEngine.Rendering.SphericalHarmonicsL2 LightProbe;
        internal bool HasLightProbe;

        /// <summary>Snap the strands to rest on the next frame (after a cut or a pose jump).</summary>
        public void ResetSimulation() => ResetRequested = true;

        void OnEnable() => AgesHairWorld.Add(this);

        void OnDisable() => AgesHairWorld.Remove(this);

        void OnDrawGizmos()
        {
            if (drawGuides) AgesHairWorld.DrawGuides(this);
        }
    }
}

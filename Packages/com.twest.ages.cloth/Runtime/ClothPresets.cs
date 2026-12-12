// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cloth
{
    public enum ClothPreset { Default, Cape, Skirt, Flag, Curtain, HeavyLeather, Silk, [InspectorName("UE 5.9 Skeletal Mesh")] Ue59SkeletalMesh, Banner }

    /// <summary>Starting points for common fabrics. Each starts from the 5.9 defaults.</summary>
    public static class ClothPresets
    {
        public static AgesClothSettings Create(ClothPreset preset)
        {
            var settings = ScriptableObject.CreateInstance<AgesClothSettings>();
            settings.name = preset.ToString();
            Apply(settings, preset);
            return settings;
        }

        /// <summary>
        /// The preset's component settings. Only the UE 5.9 skeletal-mesh preset has any: the
        /// teleport defaults of 5.9's USkeletalMeshComponent (3 m, no rotation test, reset).
        /// </summary>
        public static void Apply(AgesCloth cloth, ClothPreset preset)
        {
            if (preset != ClothPreset.Ue59SkeletalMesh) return;
            cloth.teleportDistance = 3;
            cloth.teleportRotation = 0;
            cloth.resetAfterTeleport = true;
            cloth.MarkChanged();
        }

        public static void Apply(AgesClothSettings s, ClothPreset preset)
        {
            // Reset to the defaults first so presets do not stack.
            var fresh = ScriptableObject.CreateInstance<AgesClothSettings>();
            JsonUtility.FromJsonOverwrite(JsonUtility.ToJson(fresh), s);
            if (Application.isPlaying) Object.Destroy(fresh);
            else Object.DestroyImmediate(fresh);

            switch (preset)
            {
                // The defaults already are 5.9's UChaosClothConfig, and absent max distance and
                // backstop maps already disable those, as on 5.9 skeletal meshes. What is left is
                // the backstop 5.9 gives skeletal-mesh cloth migrated from its older settings
                // (new 5.9 assets have it off). The component's teleport defaults differ too:
                // see Apply(AgesCloth, ClothPreset).
                case ClothPreset.Ue59SkeletalMesh:
                    s.useLegacyBackstop = true;
                    break;
                case ClothPreset.Cape:
                    s.density = 0.35f;
                    s.bendingStiffness = new ClothWeighted(0.4f);
                    s.iterationCount = 4;
                    s.subdivisionCount = 2;
                    s.collisionThickness = 0.015f;
                    s.drag = new ClothWeighted(0.07f);
                    s.lift = new ClothWeighted(0.05f);
                    s.localDamping = 0.05f;
                    break;
                case ClothPreset.Skirt:
                    s.density = 0.3f;
                    s.bendingStiffness = new ClothWeighted(0.7f);
                    s.iterationCount = 5;
                    s.subdivisionCount = 2;
                    s.collisionThickness = 0.012f;
                    s.friction = 0.4f;
                    s.localDamping = 0.1f;
                    s.linearVelocityScale = new Vector3(0.5f, 0.5f, 0.5f);
                    break;
                case ClothPreset.Flag:
                    s.density = 0.15f;
                    s.bendingStiffness = new ClothWeighted(0.2f);
                    s.iterationCount = 3;
                    s.subdivisionCount = 2;
                    s.drag = new ClothWeighted(0.09f);
                    s.lift = new ClothWeighted(0.08f);
                    break;
                case ClothPreset.Curtain:
                    s.density = 0.4f;
                    s.bendingStiffness = new ClothWeighted(0.25f);
                    s.iterationCount = 6;
                    s.subdivisionCount = 2;
                    s.collisionThickness = 0.02f;
                    s.damping = 0.05f;
                    s.friction = 0.3f;
                    break;
                case ClothPreset.Banner:
                    // Narrow hanging cloth: stiffer than a curtain so it flaps instead of folding up.
                    s.density = 0.3f;
                    s.bendingStiffness = new ClothWeighted(0.45f);
                    s.iterationCount = 5;
                    s.subdivisionCount = 2;
                    s.collisionThickness = 0.015f;
                    s.damping = 0.04f;
                    s.drag = new ClothWeighted(0.09f);
                    s.lift = new ClothWeighted(0.06f);
                    break;
                case ClothPreset.HeavyLeather:
                    s.density = 1.1f;
                    s.useBendingElements = true;
                    s.bendingStiffness = new ClothWeighted(1);
                    s.bucklingRatio = 0.5f;
                    s.bucklingStiffness = new ClothWeighted(0.8f);
                    s.iterationCount = 8;
                    s.subdivisionCount = 2;
                    s.damping = 0.08f;
                    s.friction = 0.7f;
                    break;
                case ClothPreset.Silk:
                    s.density = 0.08f;
                    s.bendingStiffness = new ClothWeighted(0.05f);
                    s.iterationCount = 3;
                    s.subdivisionCount = 2;
                    s.damping = 0.005f;
                    s.friction = 0.15f;
                    s.drag = new ClothWeighted(0.12f);
                    s.lift = new ClothWeighted(0.1f);
                    break;
            }
            s.MarkChanged();
        }
    }
}

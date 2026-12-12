// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Water.Editor
{
    /// <summary>The Hub's Set up for water: the renderer feature, the URP textures it reads and the manager and surface objects.</summary>
    public sealed class WaterSystemSetup : IAgesSystemSetup
    {
        public string Package => "com.twest.ages.water";

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return AgesSetupKit.RendererFeature("AgesWaterRendererFeature", "Water");
            yield return AgesSetupKit.UrpOption("m_RequireDepthTexture", "Depth texture", "Turns on the URP asset's Depth Texture, which the water fades with.");
            yield return AgesSetupKit.UrpOption("m_RequireOpaqueTexture", "Opaque texture", "Turns on the URP asset's Opaque Texture, which the water refracts.");
            yield return new AgesSetupStep
            {
                Name = "Water manager and surface",
                Detail = "Adds the Water Manager and the Water Surface that draws the bodies (lakes, oceans, rivers are added from GameObject > AGES > Water).",
                SceneScope = true,
                IsDone = () => Object.FindAnyObjectByType<AgesWaterManager>() != null && Object.FindAnyObjectByType<AgesWaterSurface>() != null,
                Apply = () => WaterMenus.EnsureSurface(),
            };
        }
    }
}

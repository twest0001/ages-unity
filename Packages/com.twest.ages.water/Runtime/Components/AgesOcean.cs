// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Water everywhere in the zone outside the outline (the outline is the land).</summary>
    [AddComponentMenu("AGES/Water/Ocean")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesOcean : AgesWaterVolume
    {
        public AgesWaterWavesAsset waves;
        public override int BodyType => AgesWaterH.AGES_WATER_BODY_OCEAN;
        public override AgesWaterWavesAsset Waves => waves;
        public override int MinPoints => 3;
        public override void ResetShape() => Square(10f, 0f);
    }
}

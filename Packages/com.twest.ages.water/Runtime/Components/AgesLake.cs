// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Water
{
    /// <summary>Water inside a closed outline.</summary>
    [AddComponentMenu("AGES/Water/Lake")]
    [UnityEngine.Icon("Packages/com.twest.ages.water/Editor/Icons/AgesWaterComponent.png")]
    public sealed class AgesLake : AgesWaterVolume
    {
        public AgesWaterWavesAsset waves;
        public override int BodyType => AgesWaterH.AGES_WATER_BODY_LAKE;
        public override AgesWaterWavesAsset Waves => waves;
        public override int MinPoints => 3;
        public override void ResetShape() => Square(20f, 5f);
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Water
{
    /// <summary>A flowing strip along an open spline. Rivers have no waves.</summary>
    [AddComponentMenu("AGES/Water/River")]
    public sealed class AgesRiver : AgesWaterVolume
    {
        public override int BodyType => AgesWaterH.AGES_WATER_BODY_RIVER;
        public override int MinPoints => 2;

        public override void ResetShape()
        {
            points.Clear();
            for (int i = 0; i < 3; ++i)
                points.Add(new WaterPoint { position = new Vector3(0f, 0f, i * 15f), width = 8f, depth = 2f, velocity = 2f });
        }
    }
}

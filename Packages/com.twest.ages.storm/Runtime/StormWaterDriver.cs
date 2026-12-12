// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Water;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>Raises flood water with the storm: lakes, rivers and the ocean by changing their height, and any plain objects (a flood plane) by moving them up.</summary>
    [AddComponentMenu("AGES/Storm Director/Storm Water Driver")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormWaterDriver.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormWaterDriver : StormDriver
    {
        [Tooltip("Water bodies that rise with the flood.")]
        public AgesWaterVolume[] waterBodies;
        [Tooltip("Plain objects that rise with the flood (a flood plane, a mesh). They move up by the water level.")]
        public Transform[] floodObjects;
        [Min(0f), Tooltip("Multiplier on the storm's water level: 1 raises the water as much as the timeline says.")]
        public float scale = 1f;

        float[] _baseBody;
        float[] _baseObject;
        float _sent = float.NaN;

        /// <summary>The water height above normal that was last applied, in meters.</summary>
        public float CurrentLevelM { get; private set; }

        protected override void Apply(in StormState s)
        {
            float level = s.Values.waterLevelM * scale;
            CurrentLevelM = level;
            if (!float.IsNaN(_sent) && Mathf.Abs(level - _sent) < 0.002f) return;
            if (_baseBody == null) SaveBases();
            _sent = level;
            for (int i = 0; waterBodies != null && i < waterBodies.Length; i++)
            {
                var w = waterBodies[i];
                if (w == null) continue;
                w.heightOffset = _baseBody[i] + level;
                w.MarkDirty();
            }
            for (int i = 0; floodObjects != null && i < floodObjects.Length; i++)
            {
                var t = floodObjects[i];
                if (t == null) continue;
                var p = t.position; p.y = _baseObject[i] + level; t.position = p;
            }
        }

        void SaveBases()
        {
            _baseBody = new float[waterBodies != null ? waterBodies.Length : 0];
            for (int i = 0; i < _baseBody.Length; i++) _baseBody[i] = waterBodies[i] != null ? waterBodies[i].heightOffset : 0f;
            _baseObject = new float[floodObjects != null ? floodObjects.Length : 0];
            for (int i = 0; i < _baseObject.Length; i++) _baseObject[i] = floodObjects[i] != null ? floodObjects[i].position.y : 0f;
        }

        protected override void Restore()
        {
            if (_baseBody == null) return;
            for (int i = 0; waterBodies != null && i < waterBodies.Length && i < _baseBody.Length; i++)
                if (waterBodies[i] != null) { waterBodies[i].heightOffset = _baseBody[i]; waterBodies[i].MarkDirty(); }
            for (int i = 0; floodObjects != null && i < floodObjects.Length && i < _baseObject.Length; i++)
                if (floodObjects[i] != null) { var p = floodObjects[i].position; p.y = _baseObject[i]; floodObjects[i].position = p; }
            _baseBody = null; _baseObject = null; _sent = float.NaN; CurrentLevelM = 0f;
        }
    }
}

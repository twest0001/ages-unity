// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Cine;
using UnityEngine;

namespace Ages.Cine.Demo
{
    /// <summary>Drives a lamp from a float track named "glow".</summary>
    public sealed class CineLamp : MonoBehaviour, ICinematicPropertyTarget
    {
        public Light lamp;
        public Renderer bulb;
        static readonly uint Glow = CineCooker.NameId("glow");
        MaterialPropertyBlock _block;

        public bool TryGet(uint id, double[] values, int count)
        {
            if (id != Glow || !lamp) return false;
            values[0] = lamp.intensity;
            return true;
        }

        public void Set(uint id, double[] values, int count)
        {
            if (id != Glow || !lamp) return;
            lamp.intensity = (float)values[0];
            if (!bulb) return;
            _block ??= new MaterialPropertyBlock();
            _block.SetColor("_EmissionColor", new Color(1f, 0.75f, 0.35f) * ((float)values[0] * 0.5f));
            bulb.SetPropertyBlock(_block);
        }
    }
}

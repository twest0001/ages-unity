// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Tints the target's renderers: a fading flash, or a steady tint while a lasting cue is active.</summary>
    [AddComponentMenu("AGES/Abilities/Cues/Material Flash Cue")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/Cue.png")]
    public sealed class MaterialFlashCue : CueHandler
    {
        static readonly int s_Color = Shader.PropertyToID("_BaseColor");

        [ColorUsage(false, true)] public Color color = new Color(2, 2, 2);
        [Min(0.01f)] public float flashSeconds = 0.25f;

        readonly List<Renderer> _renderers = new List<Renderer>();
        MaterialPropertyBlock _block;
        float _left;
        bool _steady;

        void Begin(in CueParameters cue, bool steady)
        {
            Restore();
            _renderers.Clear();
            if (cue.Target == null) return;
            cue.Target.GetComponentsInChildren(_renderers);
            _steady = steady;
            _left = flashSeconds;
            Paint(1);
        }

        void Paint(float weight)
        {
            if (_block == null) _block = new MaterialPropertyBlock();
            foreach (var r in _renderers)
            {
                if (r == null || r.sharedMaterial == null || !r.sharedMaterial.HasColor(s_Color)) continue;
                _block.SetColor(s_Color, Color.Lerp(r.sharedMaterial.GetColor(s_Color), color, weight));
                r.SetPropertyBlock(_block);
            }
        }

        void Restore()
        {
            foreach (var r in _renderers)
                if (r != null) r.SetPropertyBlock(null);
        }

        public override void OnExecuted(in CueParameters cue) => Begin(cue, false);
        public override void OnActive(in CueParameters cue) => Begin(cue, true);

        public override void OnRemoved(in CueParameters cue)
        {
            _steady = false;
            _left = 0;
            Restore();
            _renderers.Clear();
        }

        public override void Tick(float dt)
        {
            if (_steady || _renderers.Count == 0) return;
            _left -= dt;
            if (_left > 0) Paint(_left / flashSeconds);
            else
            {
                Restore();
                _renderers.Clear();
            }
        }

        public override void Recycle()
        {
            Restore();
            _renderers.Clear();
        }
    }
}

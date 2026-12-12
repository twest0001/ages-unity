// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Ephem
{
    public enum DayBindingTarget { LightIntensity, MaterialFloat, Event }

    /// <summary>Applies a day-cycle channel to a light, a material property or an event.</summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Ephem/Day Binding")]
    public sealed class AgesDayBinding : MonoBehaviour
    {
        public AgesEphemWorld world;
        public string channel = "channel";
        public DayBindingTarget target;
        public Light targetLight;
        public Renderer targetRenderer;
        public string materialProperty = "_EmissionStrength";
        public float scale = 1, offset;
        public UnityEvent<float> onValue = new UnityEvent<float>();

        AgesEphemWorld _subscribed;
        MaterialPropertyBlock _block;

        void OnEnable() => Subscribe();
        void OnDisable() => Unsubscribe();
        void Update() => Subscribe(); // follows a world assigned or enabled later

        void Subscribe()
        {
            var wanted = world != null ? world : AgesEphemWorld.Main;
            if (wanted == _subscribed) return;
            Unsubscribe();
            _subscribed = wanted;
            if (_subscribed != null) _subscribed.FrameUpdated += Apply;
        }

        void Unsubscribe()
        {
            if (_subscribed != null) _subscribed.FrameUpdated -= Apply;
            _subscribed = null;
        }

        void Apply(AgesEphemWorld source)
        {
            if (!source.TrySample(channel, out float value)) return;
            value = value * scale + offset;
            switch (target)
            {
                case DayBindingTarget.LightIntensity:
                    if (targetLight != null) targetLight.intensity = Mathf.Max(0, value);
                    break;
                case DayBindingTarget.MaterialFloat:
                    if (targetRenderer == null) break;
                    if (_block == null) _block = new MaterialPropertyBlock();
                    targetRenderer.GetPropertyBlock(_block);
                    _block.SetFloat(materialProperty, value);
                    targetRenderer.SetPropertyBlock(_block);
                    break;
                default:
                    onValue.Invoke(value);
                    break;
            }
        }
    }
}

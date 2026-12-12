// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Ephem
{
    public enum DayBindingTarget { LightIntensity, MaterialFloat, Event }

    /// <summary>Applies a day-cycle channel to a light, a material property or an event.</summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Ephem/Day Binding")]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemComponent.png")]
    public sealed class AgesDayBinding : MonoBehaviour
    {
        [Tooltip("Day cycle world that supplies the channel value; empty uses the main one.")]
        public AgesEphemWorld world;
        [Tooltip("Name of the day profile channel to read.")]
        public string channel = "channel";
        [Tooltip("What the value drives: a light's intensity, a material float, or a UnityEvent.")]
        public DayBindingTarget target;
        [Tooltip("Light whose intensity follows the channel, when the target is Light Intensity.")]
        public Light targetLight;
        [Tooltip("Renderer whose material property follows the channel, when the target is Material Float.")]
        public Renderer targetRenderer;
        [Tooltip("Name of the material float property to set, when the target is Material Float.")]
        public string materialProperty = "_EmissionStrength";
        [Tooltip("The channel value is multiplied by the first number, then the second is added.")]
        public float scale = 1, offset;
        [Tooltip("Called with the scaled channel value each frame, when the target is Event.")]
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

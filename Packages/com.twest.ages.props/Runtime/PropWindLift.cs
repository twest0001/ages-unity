// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Props
{
    /// <summary>
    /// Lets the wind push, lift and tumble a Rigidbody. The wind comes from <see cref="PropWind"/>: AGES Wind when its package
    /// is installed (through the bridge), else a constant fallback the game sets.
    /// </summary>
    [AddComponentMenu("AGES/Prop Tagger/Prop Wind Lift")]
    [RequireComponent(typeof(Rigidbody))]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.props/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.props/Editor/Icons/PropWindLift.png")]
    public sealed class PropWindLift : MonoBehaviour
    {
        [Min(0), Tooltip("Area the wind pushes on, in square meters.")]
        public float dragArea = 0.5f;

        [Min(0), Tooltip("How hard the wind pushes along its direction. 1 is a flat plate.")]
        public float dragCoefficient = 1f;

        [Min(0), Tooltip("How much the wind lifts the prop once it is strong enough. 0 never lifts.")]
        public float liftCoefficient = 0.3f;

        [Min(0), Tooltip("Wind speed in meters per second below which the prop does not react (it is held by its own weight and grip).")]
        public float threshold = 4f;

        [Range(0, 1), Tooltip("How much the prop spins and tumbles once it is moving in the wind.")]
        public float tumble = 0.4f;

        [Min(0), Tooltip("Largest force in newtons the wind can apply, so one gust cannot launch the prop.")]
        public float maxForce = 5000f;

        Rigidbody _body;
        float _seed;

        /// <summary>The wind used last step, for debugging.</summary>
        public Vector3 LastWind { get; private set; }

        void Awake() { _body = GetComponent<Rigidbody>(); _seed = Random.value * 100f; }

        /// <summary>Takes area, lift and threshold from the prop's material and size.</summary>
        public void FitTo(PropTag tag)
        {
            var m = PropPresets.Material(tag.material);
            dragArea = tag.WindArea;
            dragCoefficient = 1f;
            liftCoefficient = Mathf.Lerp(0.05f, 0.6f, m.windCatch);
            threshold = Mathf.Clamp(PropWindMath.SlideSpeed(tag.Mass, dragArea, dragCoefficient, m.friction) * 0.5f, 1f, 40f);
            tumble = Mathf.Clamp01(m.windCatch * 0.6f);
            maxForce = Mathf.Max(50f, tag.Mass * 60f);
        }

        /// <summary>Wind speed at which a prop of this mass starts to slide.</summary>
        public float SlideSpeed(float mass, float friction) => PropWindMath.SlideSpeed(mass, dragArea, dragCoefficient, friction);

        /// <summary>Wind speed at which a prop of this mass lifts off.</summary>
        public float LiftSpeed(float mass) => PropWindMath.LiftSpeed(mass, dragArea, liftCoefficient);

        void FixedUpdate()
        {
            if (_body == null || _body.isKinematic) return;
            var wind = PropWind.At(_body.worldCenterOfMass);
            LastWind = wind;
            var force = PropWindMath.Force(wind, _body.linearVelocity, dragArea, dragCoefficient, liftCoefficient, threshold);
            if (force == Vector3.zero) return;
            if (force.sqrMagnitude > maxForce * maxForce) force = force.normalized * maxForce;
            _body.AddForce(force, ForceMode.Force);
            if (tumble > 0f)
            {
                float t = Time.time * 1.7f + _seed;
                var noise = new Vector3(Mathf.PerlinNoise(t, 0.1f) - 0.5f, Mathf.PerlinNoise(0.2f, t) - 0.5f, Mathf.PerlinNoise(t, t) - 0.5f);
                _body.AddTorque(noise * (force.magnitude * tumble * 0.5f), ForceMode.Force);
            }
        }
    }
}

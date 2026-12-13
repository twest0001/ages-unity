// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.Cloth
{
    /// <summary>
    /// Pins the cloth particle nearest to this object (a stake, a hand, a hook, a vehicle) to it
    /// while enabled. With a Rigidbody here the cloth also pulls on the body. The pin lets go when
    /// its force passes <see cref="breakForce"/>; <see cref="onBreak"/> then fires. A script-only
    /// way to do the same is <see cref="AgesCloth.AddPin"/>.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Cloth/Cloth Anchor")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothAnchor.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothAnchor : MonoBehaviour
    {
        [Tooltip("The cloth to hold. Empty: the nearest cloth in the parents of this object.")]
        public AgesCloth cloth;
        [Min(-1), Tooltip("Simulation particle to hold. -1: the one nearest to this object when the pin starts.")]
        public int particle = -1;
        [Min(0), AgesUnit("m"), Tooltip("With particle -1, only particles this close are picked up. 0: any distance.")]
        public float searchRadius = 0.5f;
        [Range(0.001f, 1), Tooltip("How hard the pin pulls; 1 holds rigidly, lower lets the cloth lag behind like a stretchy cord.")]
        public float strength = 1;
        [Min(0), AgesUnit("m"), Tooltip("The particle moves freely within this distance of the pin, like a loose loop.")]
        public float maxDistance;
        [Min(0), AgesUnit("N"), Tooltip("The pin lets go when the cloth pulls harder than this. 0: never.")]
        public float breakForce;
        [Tooltip("With a Rigidbody on this object, the cloth pulls back on it (wind on a tarp drags a light stake).")]
        public bool pullRigidbody = true;
        [Tooltip("Hold again when the component is enabled after it broke.")]
        public bool rearmOnEnable = true;
        [Tooltip("Called once when the pin lets go under load.")]
        public UnityEvent onBreak = new UnityEvent();

        int _pin = -1;
        AgesCloth _bound;

        /// <summary>The pin id on the cloth, or -1 while not attached.</summary>
        public int PinId => _pin;
        /// <summary>The pin's state after the last simulated frame.</summary>
        public ClothPinState State => _bound && _bound.TryGetPin(_pin, out var s) ? s : default;
        /// <summary>The force the cloth puts on this object, newtons (the opposite of the pin's force on the cloth).</summary>
        public Vector3 Force => -State.force;
        /// <summary>True while the pin holds its particle.</summary>
        public bool IsHolding => State.status == ClothPinStatus.Holding;
        /// <summary>The cloth this pin is attached to, or null.</summary>
        public AgesCloth BoundCloth => _bound;

        AgesCloth Target => cloth ? cloth : GetComponentInParent<AgesCloth>();

        void OnEnable()
        {
            if (rearmOnEnable && _bound && _pin >= 0) _bound.RearmPin(_pin);
        }

        void OnDisable() => Release();

        void OnDestroy() => Release();

        // Attaches as soon as the cloth simulates (it may start after this component).
        void Update() => TryAttach();

        /// <summary>Attaches to the cloth now if it simulates and a particle is in reach. True while attached.</summary>
        public bool TryAttach()
        {
            var target = Target;
            if (_bound && (_bound != target || !_bound.IsSimulating)) Release();
            if (_bound) return true;
            if (!target || !target.IsSimulating) return false;
            int p = particle >= 0 ? particle : target.FindNearestParticle(transform.position, searchRadius > 0 ? searchRadius : float.PositiveInfinity);
            if (p < 0 || p >= target.ParticleCount) return false;
            _pin = target.AddPin(p, transform.position, strength, maxDistance, breakForce);
            var body = GetComponent<Rigidbody>();
            if (body) target.AttachPin(_pin, body, body.transform.InverseTransformPoint(transform.position), pullRigidbody);
            else target.AttachPin(_pin, transform);
            target.PinBroke += OnPinBroke;
            _bound = target;
            return true;
        }

        /// <summary>Applies edits to strength, max distance and break force made at runtime.</summary>
        public void ApplyLimits()
        {
            if (_bound) _bound.SetPinLimits(_pin, strength, maxDistance, breakForce);
        }

        /// <summary>Holds again after a break.</summary>
        public void Rearm()
        {
            if (_bound) _bound.RearmPin(_pin);
        }

        /// <summary>Lets go of the cloth (the next Update picks a particle again while enabled).</summary>
        public void Release()
        {
            if (_bound)
            {
                _bound.PinBroke -= OnPinBroke;
                _bound.RemovePin(_pin);
            }
            _bound = null;
            _pin = -1;
        }

        void OnPinBroke(AgesCloth c, ClothPinBreak e)
        {
            if (e.pin == _pin) onBreak.Invoke();
        }

        void OnValidate()
        {
            if (Application.isPlaying) ApplyLimits();
        }

        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1f, 0.6f, 0.1f);
            Gizmos.DrawWireSphere(transform.position, Mathf.Max(maxDistance, 0.02f));
            if (_bound && _pin >= 0)
            {
                var s = State;
                Gizmos.DrawLine(transform.position, s.position);
                return;
            }
            var c = Target;
            if (!c || !c.asset || c.asset.lods.Count == 0) return;
            int p = particle >= 0 ? particle : c.FindNearestParticle(transform.position, searchRadius > 0 ? searchRadius : float.PositiveInfinity);
            if (p < 0) return;
            var to = c.IsSimulating ? c.GetParticlePosition(p)
                : c.transform.TransformPoint(c.asset.lods[Mathf.Clamp(c.lod, 0, c.asset.lods.Count - 1)].positions[p]);
            Gizmos.DrawLine(transform.position, to);
        }
    }
}

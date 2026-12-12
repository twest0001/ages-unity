// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Props
{
    /// <summary>
    /// Marks an object as a prop: what it is made of, how big it is, how much it weighs and what players should see it called.
    /// <see cref="Apply"/> turns that into a Rigidbody and a collider material.
    /// </summary>
    [AddComponentMenu("AGES/Prop Tagger/Prop Tag")]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.props/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.props/Editor/Icons/PropTag.png")]
    public sealed class PropTag : MonoBehaviour
    {
        [Tooltip("What the prop is mostly made of. Sets density, friction, bounce, break strength and wind catch.")]
        public PropMaterialKind material = PropMaterialKind.Wood;

        [Tooltip("Size class used when the object has no renderer or collider to measure.")]
        public PropSizeClass sizeClass = PropSizeClass.Medium;

        [Tooltip("Measure the size from the object's renderers instead of using the size class.")]
        public bool measureFromRenderers = true;

        [Tooltip("Use the mass below instead of the estimate from material and size.")]
        public bool overrideMass;

        [Min(0.01f), Tooltip("Mass in kilograms, used when Override mass is on.")]
        public float massKg = 10f;

        [Tooltip("Never moves: no Rigidbody is added and an existing one is made kinematic.")]
        public bool fixedInPlace;

        [Tooltip("Name shown to players, for example the Hendersons' hot tub. Empty: the object's name.")]
        public string displayName;

        [Tooltip("Reacts to the wind: adds a Prop Wind Lift when you press Apply.")]
        public bool windLiftable;

        [Tooltip("Can be broken: adds a Prop Breakable when you press Apply.")]
        public bool breakable;

        /// <summary>The name to show: the display name, else the object's name.</summary>
        public string DisplayName => string.IsNullOrWhiteSpace(displayName) ? name : displayName;

        /// <summary>Size in meters: measured from renderers (world scale) or the size class.</summary>
        public Vector3 Size => measureFromRenderers && TryMeasure(out var s) ? s : PropPresets.NominalSize(sizeClass);

        /// <summary>Mass in kilograms: the override or the estimate.</summary>
        public float Mass => overrideMass ? massKg : PropPresets.EstimateMass(material, Size);

        /// <summary>Weight band of <see cref="Mass"/>.</summary>
        public PropWeightClass Weight => fixedInPlace ? PropWeightClass.Immovable : PropPresets.WeightOf(Mass);

        /// <summary>Largest face area of the box that catches wind, in square meters.</summary>
        public float WindArea => PropPresets.EstimateWindArea(material, Size);

        /// <summary>World-space size of the object's renderers, or false when it has none.</summary>
        public bool TryMeasure(out Vector3 size)
        {
            var renderers = GetComponentsInChildren<Renderer>();
            bool any = false;
            var b = new Bounds();
            foreach (var r in renderers)
            {
                if (r is ParticleSystemRenderer || r is TrailRenderer || r is LineRenderer) continue;
                if (!any) { b = r.bounds; any = true; }
                else b.Encapsulate(r.bounds);
            }
            size = any ? b.size : default;
            return any && b.size.sqrMagnitude > 1e-8f;
        }

        /// <summary>Writes mass, drag and collider material to the physics components. Adds a Rigidbody when needed.</summary>
        public void Apply()
        {
            var body = GetComponent<Rigidbody>();
            if (fixedInPlace)
            {
                if (body != null) body.isKinematic = true;
            }
            else
            {
                if (body == null) body = gameObject.AddComponent<Rigidbody>();
                body.isKinematic = false;
                body.mass = Mass;
                body.linearDamping = 0.05f;
                body.angularDamping = Mathf.Lerp(0.5f, 0.05f, Mathf.Clamp01(Mass / 50f));
            }
            var physic = PropPhysicsMaterials.For(material);
            foreach (var c in GetComponentsInChildren<Collider>()) if (c.sharedMaterial == null) c.sharedMaterial = physic;
            var lift = GetComponent<PropWindLift>();
            if (windLiftable && lift == null && !fixedInPlace) { lift = gameObject.AddComponent<PropWindLift>(); lift.FitTo(this); }
            if (lift != null) lift.enabled = windLiftable && !fixedInPlace;
            var brk = GetComponent<PropBreakable>();
            if (breakable && brk == null) { brk = gameObject.AddComponent<PropBreakable>(); brk.FitTo(this); }
            if (brk != null) brk.enabled = breakable;
        }
    }

    /// <summary>Runtime physics materials per prop material, created on demand and shared.</summary>
    public static class PropPhysicsMaterials
    {
        static readonly PhysicsMaterial[] s_Cache = new PhysicsMaterial[System.Enum.GetValues(typeof(PropMaterialKind)).Length];

        /// <summary>The shared physics material for a prop material.</summary>
        public static PhysicsMaterial For(PropMaterialKind kind)
        {
            int i = (int)kind;
            if (s_Cache[i] == null)
            {
                var d = PropPresets.Material(kind);
                s_Cache[i] = new PhysicsMaterial("Prop " + kind)
                {
                    dynamicFriction = d.friction, staticFriction = Mathf.Min(1f, d.friction + 0.1f), bounciness = d.bounce,
                    hideFlags = HideFlags.DontSave
                };
            }
            return s_Cache[i];
        }
    }
}

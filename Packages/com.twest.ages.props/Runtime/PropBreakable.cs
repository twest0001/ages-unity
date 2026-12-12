// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Props
{
    /// <summary>How a prop breaks.</summary>
    public enum PropBreakMode
    {
        /// <summary>A hard enough hit breaks it: it is replaced by the debris prefab or simply released.</summary>
        Impact,
        /// <summary>Its joints (nails, hinges, straps) snap under force. Ideal for boards nailed to a frame.</summary>
        Joint,
        /// <summary>AGES Destruction breaks it into pieces (needs the AGES Destruction package and a collection).</summary>
        Destruction
    }

    /// <summary>Hooks the destruction package into <see cref="PropBreakable"/>. Set by the bridge assembly.</summary>
    public static class PropBreakBridge
    {
        /// <summary>Makes the object ready to break with AGES Destruction. Returns false when the package is not installed.</summary>
        public static Func<PropBreakable, bool> Prepare;
        /// <summary>Breaks it now. Returns false when it could not.</summary>
        public static Func<PropBreakable, Vector3, float, bool> Break;
        /// <summary>True when the destruction package is installed.</summary>
        public static bool Available => Prepare != null;
    }

    /// <summary>
    /// Makes a prop breakable. Impact mode watches collisions; Joint mode sets the break force of the joints on the object so
    /// nailed boards tear off in a storm; Destruction mode hands over to AGES Destruction.
    /// </summary>
    [AddComponentMenu("AGES/Prop Tagger/Prop Breakable")]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.props/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.props/Editor/Icons/PropBreakable.png")]
    public sealed class PropBreakable : MonoBehaviour
    {
        [Tooltip("Impact: a hard hit breaks it. Joint: its joints snap under force. Destruction: AGES Destruction breaks it into pieces.")]
        public PropBreakMode mode = PropBreakMode.Impact;

        [Min(0), Tooltip("Impulse in newton seconds that breaks it (Impact mode).")]
        public float impactThreshold = 30f;

        [Min(0), Tooltip("Force in newtons that snaps each joint (Joint mode). Use a small number for a loose nail, a large one for a bolt.")]
        public float jointBreakForce = 400f;

        [Min(0), Tooltip("Torque in newton meters that snaps each joint (Joint mode).")]
        public float jointBreakTorque = 400f;

        [Tooltip("Spawned in place of the prop when it breaks (Impact mode). Empty: the prop stays and is only released.")]
        public GameObject debrisPrefab;

        [Tooltip("Hide the prop when it breaks into debris.")]
        public bool hideOnBreak = true;

        [Tooltip("The destruction collection asset (Destruction mode).")]
        public ScriptableObject destructionCollection;

        /// <summary>True after it broke.</summary>
        public bool IsBroken { get; private set; }

        /// <summary>Raised once when it breaks, with the impulse or force that did it (newton seconds or newtons).</summary>
        public event Action<PropBreakable, float> Broken;

        void Awake()
        {
            if (mode == PropBreakMode.Joint) ApplyJointLimits();
            if (mode == PropBreakMode.Destruction) PropBreakBridge.Prepare?.Invoke(this);
        }

        /// <summary>Takes thresholds from the prop's material and mass.</summary>
        public void FitTo(PropTag tag)
        {
            var m = PropPresets.Material(tag.material);
            impactThreshold = Mathf.Max(1f, m.breakStrength * Mathf.Max(1f, Mathf.Sqrt(tag.Mass)));
            jointBreakForce = Mathf.Max(50f, m.breakStrength * tag.Mass * 4f);
            jointBreakTorque = jointBreakForce;
        }

        /// <summary>Sets the break force on every joint of this object.</summary>
        public int ApplyJointLimits()
        {
            int n = 0;
            foreach (var j in GetComponents<Joint>())
            {
                j.breakForce = jointBreakForce;
                j.breakTorque = jointBreakTorque;
                n++;
            }
            return n;
        }

        void OnCollisionEnter(Collision c)
        {
            if (mode != PropBreakMode.Impact || IsBroken) return;
            float impulse = c.impulse.magnitude;
            if (impulse >= impactThreshold) Break(c.GetContact(0).point, impulse);
        }

        // Unity calls this when one of this object's joints snaps.
        void OnJointBreak(float breakForce)
        {
            if (mode != PropBreakMode.Joint || IsBroken) return;
            // The prop is loose once its last joint is gone (the broken joint is destroyed after this call).
            var left = GetComponents<Joint>();
            if (left.Length <= 1) MarkBroken(breakForce);
        }

        /// <summary>Breaks it now.</summary>
        public void Break(Vector3 point, float force)
        {
            if (IsBroken) return;
            switch (mode)
            {
                case PropBreakMode.Joint:
                    foreach (var j in GetComponents<Joint>()) { if (Application.isPlaying) Destroy(j); else DestroyImmediate(j); }
                    var body = GetComponent<Rigidbody>();
                    if (body != null) body.isKinematic = false;
                    break;
                case PropBreakMode.Destruction:
                    if (PropBreakBridge.Break == null || !PropBreakBridge.Break(this, point, force)) return;
                    break;
                default:
                    if (debrisPrefab != null) Instantiate(debrisPrefab, transform.position, transform.rotation, transform.parent);
                    if (hideOnBreak && debrisPrefab != null) gameObject.SetActive(false);
                    else { var b = GetComponent<Rigidbody>(); if (b != null) b.isKinematic = false; }
                    break;
            }
            MarkBroken(force);
        }

        void MarkBroken(float force)
        {
            IsBroken = true;
            Broken?.Invoke(this, force);
        }
    }
}

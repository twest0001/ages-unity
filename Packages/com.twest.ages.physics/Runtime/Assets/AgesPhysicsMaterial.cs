// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Physics
{
    public enum AgesCombineMode
    {
        Average = AgesPhysH.AGES_PHYS_COMBINE_AVERAGE,
        Min = AgesPhysH.AGES_PHYS_COMBINE_MIN,
        Multiply = AgesPhysH.AGES_PHYS_COMBINE_MULTIPLY,
        Max = AgesPhysH.AGES_PHYS_COMBINE_MAX,
    }

    /// <summary>
    /// Surface and bulk properties of an AGES collider. When two touching shapes use
    /// different combine modes, the later mode in the list wins (Average, Min,
    /// Multiply, Max). Editing the asset updates running worlds.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Physics/Physics Material", fileName = "PhysicsMaterial")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/Material.png")]
    [Ages.EditorKit.AgesDefaultAsset("Physics")]
    public sealed class AgesPhysicsMaterial : ScriptableObject
    {
        [Tooltip("Sliding friction coefficient."), Min(0)] public float friction = 0.5f;
        [Tooltip("Friction that holds a resting contact. 0 uses Friction."), Min(0)] public float staticFriction;
        [Tooltip("Bounciness, 0 to 1."), Range(0, 1)] public float restitution = 0.1f;
        [Tooltip("Mass per volume, kg/m³ (water is 1000)."), Min(0.001f)] public float density = 1000f;
        [Tooltip("How the friction of two touching shapes is combined: average, minimum, multiply, or maximum.")]
        public AgesCombineMode frictionCombine = AgesCombineMode.Average;
        [Tooltip("How the bounciness of two touching shapes is combined: average, minimum, multiply, or maximum.")]
        public AgesCombineMode restitutionCombine = AgesCombineMode.Average;
        [Tooltip("Linear drag added to bodies using this material, per second."), Min(0)] public float linearDrag;
        [Tooltip("Angular drag, per second."), Min(0)] public float angularDrag;
        [Tooltip("Speed below which a body counts as resting, m/s. Negative: library default (0.01).")]
        public float sleepLinearThreshold = -1f;
        [Tooltip("Angular speed below which a body counts as resting, rad/s. Negative: library default.")]
        public float sleepAngularThreshold = -1f;
        [Tooltip("Steps below the thresholds before sleeping. Negative: 20.")] public int sleepCounterThreshold = -1;
        [Tooltip("Extra 'sticky' friction impulse, kg·m/s."), Min(0)] public float baseFrictionImpulse;
        [Tooltip("Host surface id, returned by character queries (footsteps). 0 = none.")] public int surfaceType;

        [SerializeField, HideInInspector] ulong stableId;

        /// <summary>The id registered with the library. Derived from the asset's GUID.</summary>
        public ulong Id
        {
            get
            {
                if (stableId == 0)
                {
#if UNITY_EDITOR
                    string guid = UnityEditor.AssetDatabase.AssetPathToGUID(UnityEditor.AssetDatabase.GetAssetPath(this));
                    if (!string.IsNullOrEmpty(guid))
                    {
                        stableId = PhysSystem.NonZero(PhysSystem.Fnv64(guid));
                        UnityEditor.EditorUtility.SetDirty(this);
                        return stableId;
                    }
#endif
                    // A material made in code: any id unique in this process will do.
                    stableId = PhysSystem.NonZero(PhysSystem.Fnv64((ulong)GetEntityId().GetHashCode(), PhysSystem.Fnv64("runtime-material")));
                }
                return stableId;
            }
        }

        public AgesPhysMaterial ToNative() => new AgesPhysMaterial
        {
            size = (uint)Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf<AgesPhysMaterial>(),
            version = AgesPhysH.AGES_PHYS_MATERIAL_VERSION,
            friction = friction,
            static_friction = staticFriction,
            restitution = restitution,
            density = density,
            linear_drag = linearDrag,
            angular_drag = angularDrag,
            sleep_linear_threshold = sleepLinearThreshold,
            sleep_angular_threshold = sleepAngularThreshold,
            sleep_counter_threshold = sleepCounterThreshold,
            base_friction_impulse = baseFrictionImpulse,
            friction_combine = (int)frictionCombine,
            restitution_combine = (int)restitutionCombine,
            surface_type = (uint)Mathf.Max(0, surfaceType),
        };

        /// <summary>Registers (or updates) this material and returns its id.</summary>
        public ulong Register()
        {
            PhysSystem.SetMaterial(Id, ToNative());
            return Id;
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            // A duplicated asset copies the field: take the id from the new GUID.
            string guid = UnityEditor.AssetDatabase.AssetPathToGUID(UnityEditor.AssetDatabase.GetAssetPath(this));
            if (!string.IsNullOrEmpty(guid))
            {
                ulong id = PhysSystem.NonZero(PhysSystem.Fnv64(guid));
                if (stableId != id) stableId = id;
            }
            if (PhysSystem.IsAttached && PhysSystem.HasMaterial(Id)) Register();
        }
#endif
    }
}

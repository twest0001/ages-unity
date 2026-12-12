// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>How one plant bends in the wind (Make Foliage Sway picks it by size).</summary>
    public enum FoliageSwayKind
    {
        /// <summary>Small potted plant or flowers: the whole plant leans and leaves flutter.</summary>
        Potted,
        /// <summary>Taller plant or shrub: a stiffer stem that bends mostly near the top.</summary>
        Shrub,
        /// <summary>Ivy and climbers on a wall: little lean, mostly leaf flutter.</summary>
        Ivy,
    }

    /// <summary>
    /// Makes one plant renderer sway in the scene's wind with a vertex shader (no per-frame mesh work). It sits on the plant
    /// object that Make Foliage Sway changed and remembers what to put back. All plants share one smoothed wind value:
    /// the stronger of the Wind World and the Cloth Wind at the plants, so the banners and the plants feel the same wind.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep the list
    [AddComponentMenu("AGES/Wind/Foliage Sway")]
    [Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    [HelpURL("Packages/com.twest.ages.wind/Documentation~/index.md")]
    public sealed class AgesFoliageSway : MonoBehaviour
    {
        static readonly int s_WindId = Shader.PropertyToID("_AgesWindSway");
        static readonly int s_ShapeId = Shader.PropertyToID("_AgesSwayShape");
        static readonly int s_FlutterId = Shader.PropertyToID("_AgesSwayFlutter");
        static readonly List<AgesFoliageSway> s_Active = new List<AgesFoliageSway>();
        static Vector3 s_Wind;
        static float s_WindTime = -1;
        static Func<Vector3, float, Vector3> s_ClothWind;
        static bool s_ClothResolved;
        static MaterialPropertyBlock s_Block;

        [Tooltip("The plant's renderer.")]
        public Renderer plant;
        [Tooltip("Materials the renderer had before Make Foliage Sway (put back by Revert).")]
        public Material[] originalMaterials = Array.Empty<Material>();
        [Tooltip("Virtual geometry renderers that were switched off so this plant draws as an ordinary mesh (Revert switches them back on).")]
        public Behaviour[] switchedOff = Array.Empty<Behaviour>();
        [Tooltip("Whether the renderer's original motion vector mode was changed, and what it was.")]
        public MotionVectorGenerationMode originalMotionVectors = MotionVectorGenerationMode.Object;
        [Tooltip("The object's static editor flags before Make Foliage Sway cleared batching (a batched plant could not sway on its own).")]
        public int originalStaticFlags = -1;
        public FoliageSwayKind kind = FoliageSwayKind.Potted;
        [Range(0, 3), Tooltip("Overall strength; 1 is the default for the plant's size, 0 holds it still.")]
        public float strength = 1f;
        [Range(0, 0.5f), Tooltip("How far the top leans at 5 m/s, as a fraction of the plant's height.")]
        public float lean = 0.1f;
        [Range(1, 4), Tooltip("Stiffness: 1 bends the whole stem, higher keeps the lower part still.")]
        public float stiffness = 1.5f;
        [Min(0), Tooltip("Leaf flutter at 5 m/s, in meters.")]
        public float flutter = 0.01f;
        [Min(0.05f), Tooltip("Sway frequency in Hz.")]
        public float frequency = 0.6f;
        [Tooltip("Height of the plant's base above the world origin, in meters (from the renderer's bounds).")]
        public float baseY;
        [Min(0.01f), Tooltip("Height of the plant in meters (from the renderer's bounds).")]
        public float height = 1f;

        /// <summary>The wind the plants feel right now (m/s, world), smoothed.</summary>
        public static Vector3 CurrentWind => s_Wind;

        /// <summary>Number of plants swaying in the open scenes.</summary>
        public static int ActiveCount => s_Active.Count;

        void OnEnable()
        {
            if (!s_Active.Contains(this)) s_Active.Add(this);
            Apply();
        }

        void OnDisable()
        {
            s_Active.Remove(this);
            if (plant) plant.SetPropertyBlock(null);
            if (s_Active.Count == 0) Shader.SetGlobalVector(s_WindId, Vector4.zero);
        }

        void OnValidate()
        {
            if (isActiveAndEnabled) Apply();
        }

        /// <summary>Sends this plant's shape to its renderer (call after changing a field from code).</summary>
        public void Apply()
        {
            if (!plant) plant = GetComponent<Renderer>();
            if (!plant) return;
            s_Block ??= new MaterialPropertyBlock();
            plant.GetPropertyBlock(s_Block);
            s_Block.SetVector(s_ShapeId, new Vector4(baseY, 1f / Mathf.Max(height, 0.01f), lean, stiffness));
            s_Block.SetVector(s_FlutterId, new Vector4(flutter, frequency, 2.1f, strength));
            plant.SetPropertyBlock(s_Block);
        }

        void Update()
        {
            // One plant (the first active one) updates the shared wind each frame; the others reuse it.
            if (s_Active.Count == 0 || s_Active[0] != this) return;
            float now = Time.time;
            if (Mathf.Approximately(now, s_WindTime)) return;
            bool first = s_WindTime < 0;
            float dt = first ? 1f : Mathf.Clamp(now - s_WindTime, 0f, 0.25f);
            s_WindTime = now;
            var center = Vector3.zero;
            for (int i = 0; i < s_Active.Count; i++) center += s_Active[i].transform.position;
            center /= s_Active.Count;
            var target = SampleWind(center, now);
            // Keep the gusts but not the per-frame noise: a short low-pass (about 0.15 s).
            s_Wind = first || dt >= 0.25f ? target : Vector3.Lerp(s_Wind, target, 1f - Mathf.Exp(-dt / 0.15f));
            Shader.SetGlobalVector(s_WindId, new Vector4(s_Wind.x, s_Wind.y, s_Wind.z, 0));
        }

        /// <summary>
        /// The wind at a point: the stronger of the Wind World and the Cloth Wind (they agree when the scene aligns them,
        /// and are not added so a scene with both does not blow twice as hard).
        /// </summary>
        public static Vector3 SampleWind(Vector3 position, float time)
        {
            var best = Vector3.zero;
            var world = WindWorld.Main;
            if (world != null && world.IsRunning && world.Sample(position, out var w)) best = w;
            ResolveCloth();
            if (s_ClothWind != null)
            {
                var c = s_ClothWind(position, time);
                if (c.sqrMagnitude > best.sqrMagnitude) best = c;
            }
            return best;
        }

        /// <summary>True when the scene has a wind the plants can follow (a running Wind World or a Cloth Wind).</summary>
        public static bool HasWind(Vector3 position)
        {
            return SampleWind(position, Time.time).sqrMagnitude > 1e-4f;
        }

        // The cloth package is optional: its static sampler is found by name, so the wind package does not depend on it.
        static void ResolveCloth()
        {
            if (s_ClothResolved) return;
            s_ClothResolved = true;
            var type = Type.GetType("Ages.Cloth.AgesClothWind, Ages.Cloth");
            var method = type?.GetMethod("Sample", BindingFlags.Public | BindingFlags.Static, null, new[] { typeof(Vector3), typeof(float) }, null);
            if (method != null) s_ClothWind = (Func<Vector3, float, Vector3>)Delegate.CreateDelegate(typeof(Func<Vector3, float, Vector3>), method);
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>
    /// A soft body on a skinned mesh: the bones drive the kinematic part of the asset's tet mesh,
    /// the rest is simulated, and the render mesh follows. Stepped by FleshWorld.
    /// </summary>
    [AddComponentMenu("AGES/Flesh/Flesh Body")]
    [RequireComponent(typeof(SkinnedMeshRenderer))]
    [HelpURL("Packages/com.twest.ages.flesh/Documentation~/index.md")]
    [UnityEngine.Icon("Packages/com.twest.ages.flesh/Editor/Icons/AgesFleshComponent.png")]
    public sealed unsafe class FleshBody : MonoBehaviour
    {
        [Tooltip("Flesh asset that defines the tet mesh, material, muscles, and attachments.")]
        public FleshAsset asset;
        [Tooltip("Run the soft body simulation; turn off to pose the mesh from the bones only.")]
        public bool simulate = true;

        [Header("Solver")]
        [Range(1, (int)AgesFleshH.AGES_FLESH_MAX_SUBSTEPS)] public int substeps = 4;
        [Range(1, (int)AgesFleshH.AGES_FLESH_MAX_ITERATIONS)] public int iterations = 2;
        [Min(0f)] public float stiffnessScale = 1f;
        [Range(0f, 1f), Tooltip("Share of velocity removed per 1/60 s.")] public float damping = 0.01f;
        [Range(0f, 1f)] public float localDamping;
        [Range(0f, 1f), Tooltip("Share of the object's own motion the body feels as inertia.")]
        public float velocityScale = 1f;

        [Header("Collision")]
        [Tooltip("Colliders the soft body collides with.")]
        public List<FleshCollider> colliders = new List<FleshCollider>();
        [Min(0f)] public float collisionThickness;
        [Range(0f, 1f)] public float friction = 0.2f;

        [Header("Muscles")]
        [Tooltip("Activate each muscle as it shortens, instead of from the values below.")]
        public bool lengthBasedActivation;
        [Range(0f, 1f), Tooltip("One activation per muscle of the asset.")]
        public float[] activations = Array.Empty<float>();

        [Header("Teleport")]
        [Min(0f), Tooltip("Meters in one frame; 0 = off.")] public float teleportDistance = 1f;
        [Min(0f), Tooltip("Degrees in one frame; 0 = off.")] public float teleportRotation = 90f;

        [Header("Gizmos (selected, while running)")]
        [Tooltip("Draw the tetrahedra as gizmos when the object is selected during play.")]
        public bool drawTets;
        [Tooltip("Draw the vertices driven by the bones as gizmos when selected during play.")]
        public bool drawKinematic;
        [Tooltip("Draw the muscle fibers as gizmos when selected during play.")]
        public bool drawFibers;
        AgesFleshDebugLine[] _lines;

        /// <summary>The last failure, shown in the inspector; null while the body runs.</summary>
        public string Error { get; internal set; }

        // Native side, owned by FleshWorld.
        internal AgesFleshInstance Handle;
        internal ulong AssetId, BindingId;
        internal Transform[] Bones = Array.Empty<Transform>();
        internal FleshRenderCopy Render;
        internal SkinnedMeshRenderer Skin;
        internal bool Simulating, PendingReset;
        internal int ParamsHash, BoneOffset, VertexOffset, ActivationOffset, ColliderOffset, ColliderCount;
        byte[] _built;

        internal bool Created => Handle.id != 0;

        /// <summary>Local bounds of the drawn copy; empty while the body is not running.</summary>
        public Bounds RenderBounds => Render != null ? Render.Mesh.bounds : default;

        void OnDrawGizmosSelected()
        {
            uint what = (drawTets ? AgesFleshH.AGES_FLESH_DEBUG_TETS : 0u) |
                        (drawKinematic ? AgesFleshH.AGES_FLESH_DEBUG_KINEMATIC : 0u) |
                        (drawFibers ? AgesFleshH.AGES_FLESH_DEBUG_FIBERS : 0u);
            if (what == 0 || !Created || !FleshSystem.IsOpen) return;
            var system = FleshSystem.Handle;
            system.Complete();
            uint count = 0;
            if (system.Api.debug_lines(system.Context, Handle, what, null, 0, &count) < 0 || count == 0) return;
            if (_lines == null || _lines.Length < count) _lines = new AgesFleshDebugLine[count];
            fixed (AgesFleshDebugLine* p = _lines)
                if (system.Api.debug_lines(system.Context, Handle, what, p, (uint)_lines.Length, &count) < 0)
                    return;
            for (int i = 0; i < count; i++)
            {
                var line = _lines[i];
                uint c = line.color; // 0xAARRGGBB
                Gizmos.color = new Color32((byte)(c >> 16), (byte)(c >> 8), (byte)c, (byte)(c >> 24));
                Gizmos.DrawLine(new Vector3(line.a.x, line.a.y, line.a.z), new Vector3(line.b.x, line.b.y, line.b.z));
            }
        }

        void OnEnable() => FleshWorld.Add(this);
        void OnDisable() => FleshWorld.Remove(this);

        /// <summary>Starts the next step from the skinned pose with zero velocity.</summary>
        public void ResetSimulation() => PendingReset = true;

        public void SetActivation(int muscle, float value)
        {
            if (muscle >= 0 && muscle < activations.Length) activations[muscle] = Mathf.Clamp01(value);
        }

        internal bool NeedsRebuild() => !ReferenceEquals(asset ? asset.Cooked : null, _built);

        internal int ParamsSignature()
        {
            int h = HashCode.Combine(substeps, iterations, stiffnessScale, damping, localDamping);
            return HashCode.Combine(h, collisionThickness, friction);
        }

        internal AgesFleshParams BuildParams()
        {
            var p = FleshSystem.DefaultParams();
            p.substeps = (uint)Mathf.Max(1, substeps);
            p.iterations = (uint)Mathf.Max(1, iterations);
            p.stiffness_scale = stiffnessScale;
            p.damping = damping;
            p.local_damping = localDamping;
            p.collision_thickness = collisionThickness;
            p.friction = friction;
            return p;
        }

        internal void Create()
        {
            DestroyNative();
            Error = null;
            _built = asset ? asset.Cooked : null;
            try
            {
                if (!asset) throw new InvalidOperationException("no flesh asset assigned");
                if (!asset.IsCooked) throw new InvalidOperationException("the flesh asset is not cooked: " + asset.CookError);
                Skin = GetComponent<SkinnedMeshRenderer>();
                var mesh = asset.renderMesh ? asset.renderMesh : Skin.sharedMesh;
                if (!mesh || asset.Binding.Length == 0) throw new InvalidOperationException("the flesh asset has no render binding");
                ResolveBones();

                AssetId = FleshSystem.Acquire(asset.Cooked, false);
                BindingId = FleshSystem.Acquire(asset.Binding, true);

                var parameters = BuildParams();
                ParamsHash = ParamsSignature();
                Simulating = simulate;
                var desc = new AgesFleshInstanceDesc
                {
                    size = (uint)sizeof(AgesFleshInstanceDesc),
                    version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                    asset_id = AssetId,
                    @params = &parameters,
                    bone_count = (uint)Bones.Length,
                    flags = simulate ? 0u : AgesFleshH.AGES_FLESH_INSTANCE_DISABLED,
                    teleport_distance = teleportDistance,
                    teleport_rotation = teleportRotation * Mathf.Deg2Rad,
                };
                var system = FleshSystem.Handle;
                AgesFleshInstance instance;
                int r = system.Api.instance_create(system.Context, &desc, &instance);
                AgesHost.DrainLog();
                AgesCore.Check(r, "flesh instance_create");
                Handle = instance;
                Render = new FleshRenderCopy(Skin, mesh);
                if (activations.Length != asset.muscles.Count) Array.Resize(ref activations, asset.muscles.Count);
            }
            catch (Exception e) // including a missing library: the body reports it and draws as before
            {
                Error = e.Message;
                Debug.LogWarning($"[ages] flesh '{name}': {e.Message}", this);
                DestroyNative();
            }
        }

        /// <summary>The asset's bones, matched by index and then by name.</summary>
        void ResolveBones()
        {
            var bones = Skin.bones;
            var byName = new Dictionary<string, Transform>();
            foreach (var b in bones)
                if (b && !byName.ContainsKey(b.name))
                    byName[b.name] = b;
            Bones = new Transform[asset.boneNames.Length];
            for (int i = 0; i < Bones.Length; i++)
            {
                if (i < bones.Length && bones[i] && bones[i].name == asset.boneNames[i]) Bones[i] = bones[i];
                else if (!byName.TryGetValue(asset.boneNames[i], out Bones[i]))
                    throw new InvalidOperationException($"the renderer has no bone named '{asset.boneNames[i]}'");
            }
        }

        internal void DestroyNative()
        {
            if (Created && FleshSystem.IsOpen)
            {
                var system = FleshSystem.Handle;
                system.Complete();
                system.Api.instance_destroy(system.Context, Handle);
            }
            Handle = default;
            if (BindingId != 0) FleshSystem.Release(BindingId);
            if (AssetId != 0) FleshSystem.Release(AssetId);
            BindingId = AssetId = 0;
            Render?.Dispose();
            Render = null;
        }

        /// <summary>The library is closing or the body is leaving: drop everything native.</summary>
        internal void Release()
        {
            DestroyNative();
            _built = null;
        }
    }
}

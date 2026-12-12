// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// CONTRACT FILE (lead-owned; our own code). The seam between the shadow
// pipeline (Track C) and the caster rasterisers (Track D).
using System;
using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows
{
    /// <summary>ages_vsm_caster_desc flags (AGES_VSM_CASTER_*).</summary>
    [Flags]
    public enum AgesVsmCasterFlags : uint
    {
        None = 0,
        CastShadow = 1u << 0,
        OftenMoving = 1u << 1,
        Deformable = 1u << 2,
        Clustered = 1u << 3,
        Hidden = 1u << 4,
    }

    /// <summary>AGES_VSM_INVALIDATE_*.</summary>
    public enum AgesVsmInvalidation
    {
        Auto = 0,
        Always = 1,
        Rigid = 2,
        Static = 3,
    }

    /// <summary>AGES_VSM_EVENT_*.</summary>
    public enum AgesVsmCasterEventType
    {
        Moved = 1,
        Deformed = 2,
        Revealed = 3,
    }

    public struct AgesVsmCasterInfo
    {
        public AgesVsmCasterFlags Flags;
        public AgesVsmInvalidation Invalidation;
        public Vector3 BoundsCenter;   // world bounding sphere (converted to double by the registry)
        public float BoundsRadius;
    }

    /// <summary>One registered caster: a native handle plus its instance range.</summary>
    public readonly struct AgesVsmCasterSlot
    {
        public readonly ulong Handle;          // ages_vsm_caster.id; 0 = none
        public readonly int FirstInstance;     // into _AgesVsmInstances
        public readonly int InstanceCount;
        public readonly uint PrimitiveIndex;   // handle index; goes into AgesVsmGpuInstance.PrimitiveIndex

        public AgesVsmCasterSlot(ulong handle, int firstInstance, int instanceCount, uint primitiveIndex)
        {
            Handle = handle; FirstInstance = firstInstance; InstanceCount = instanceCount; PrimitiveIndex = primitiveIndex;
        }

        public bool IsValid => Handle != 0;
    }

    /// <summary>
    /// Implemented by Track C over the native library. Main thread only, and only
    /// inside <see cref="IAgesVsmCasterBackend.SyncCasters"/>. Changes are batched
    /// into one native call per kind at the end of the sync.
    /// </summary>
    public interface IAgesVsmCasterRegistry
    {
        /// <summary>Reserves instance records and registers a caster ("added" invalidation, POST phase).</summary>
        AgesVsmCasterSlot Add(in AgesVsmCasterInfo info, int instanceCount);
        /// <summary>The caster moved ("moved" invalidation: PRE with old records, POST with new).</summary>
        void Update(in AgesVsmCasterSlot slot, in AgesVsmCasterInfo info);
        void Notify(in AgesVsmCasterSlot slot, AgesVsmCasterEventType evt);
        /// <summary>"Removed" invalidation (PRE). The slot's records stay readable until the PRE pass ran.</summary>
        void Remove(in AgesVsmCasterSlot slot);
        /// <summary>Writes instance records. Writes to a moved caster must come after <see cref="Update"/>.</summary>
        void WriteInstances(in AgesVsmCasterSlot slot, ReadOnlySpan<AgesVsmGpuInstance> records);
    }

    /// <summary>
    /// A shadow-caster rasteriser. Track D implements two, found by name so each
    /// branch builds without the other: meshes (hardware raster through a page
    /// window) and virtual-geometry clusters (software raster).
    /// Public parameterless constructor required.
    /// </summary>
    public interface IAgesVsmCasterBackend : IDisposable
    {
        string Name { get; }
        /// <summary>False when the GPU or the scene can't use this backend (it is then skipped).</summary>
        bool IsSupported { get; }
        /// <summary>Start of the frame, before invalidation: add, move and remove casters; write instance records.</summary>
        void SyncCasters(IAgesVsmCasterRegistry registry);
        /// <summary>
        /// After page allocation and page clears, before the static/dynamic merge and HZB:
        /// rasterise this backend's casters into the pages of every raster view
        /// (ctx.RasterViews), writing depth with 32-bit max atomics.
        /// </summary>
        void RecordRaster(RenderGraph rg, AgesVsmFrameContext ctx);
    }

    public static class AgesVsmBackends
    {
        public const string MeshCastersType = "Ages.Shadows.Casters.AgesVsmMeshCasters, Ages.Shadows.Casters";
        public const string ClusterCastersType = "Ages.Shadows.Casters.Clusters.AgesVsmClusterCasters, Ages.Shadows.Casters.Clusters";

        /// <summary>Creates every caster backend whose assembly is present.</summary>
        public static IAgesVsmCasterBackend[] CreateCasterBackends()
        {
            var mesh = Create(MeshCastersType);
            var clusters = Create(ClusterCastersType);
            if (mesh != null && clusters != null) return new[] { mesh, clusters };
            if (mesh != null) return new[] { mesh };
            if (clusters != null) return new[] { clusters };
            return Array.Empty<IAgesVsmCasterBackend>();
        }

        static IAgesVsmCasterBackend Create(string assemblyQualifiedName)
        {
            var t = Type.GetType(assemblyQualifiedName, throwOnError: false);
            return t != null ? Activator.CreateInstance(t) as IAgesVsmCasterBackend : null;
        }
    }
}

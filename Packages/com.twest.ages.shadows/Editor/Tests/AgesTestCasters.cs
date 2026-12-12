// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A caster backend that registers renderers and draws nothing: it exercises the
// registry, invalidation and static tracking without the raster backends.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Shadows.Editor.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesTestCasters : IAgesVsmCasterBackend
    {
        sealed class Entry
        {
            public AgesVsmCasterSlot Slot;
            public Matrix4x4 LocalToWorld;
        }

        readonly Dictionary<Renderer, Entry> _casters = new Dictionary<Renderer, Entry>();
        public static AgesTestCasters Last { get; private set; }
        public int Count => _casters.Count;

        public string Name => "test (no raster)";
        public bool IsSupported => true;
        public AgesTestCasters() => Last = this;

        public uint PrimitiveOf(Renderer r) => _casters.TryGetValue(r, out var e) ? e.Slot.PrimitiveIndex : uint.MaxValue;

        public void SyncCasters(IAgesVsmCasterRegistry registry)
        {
            var seen = new HashSet<Renderer>();
            foreach (var r in Object.FindObjectsByType<Renderer>())
            {
                if (!r.enabled || r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.Off) continue;
                seen.Add(r);
                var info = Info(r);
                var m = r.localToWorldMatrix;
                if (!_casters.TryGetValue(r, out var e))
                {
                    e = new Entry { Slot = registry.Add(info, 1), LocalToWorld = m };
                    _casters.Add(r, e);
                    Write(registry, r, e);
                }
                else if (e.LocalToWorld != m)
                {
                    e.LocalToWorld = m;
                    registry.Update(e.Slot, info);
                    Write(registry, r, e);
                }
            }
            var gone = new List<Renderer>();
            foreach (var kv in _casters)
                if (kv.Key == null || !seen.Contains(kv.Key)) gone.Add(kv.Key);
            foreach (var r in gone)
            {
                registry.Remove(_casters[r].Slot);
                _casters.Remove(r);
            }
        }

        static AgesVsmCasterInfo Info(Renderer r)
        {
            var flags = AgesVsmCasterFlags.CastShadow;
            var mode = AgesVsmInvalidation.Auto;
            if (r is SkinnedMeshRenderer) { flags |= AgesVsmCasterFlags.Deformable; mode = AgesVsmInvalidation.Always; }
            if (r.TryGetComponent<AgesShadowCaster>(out var o))
            {
                mode = o.invalidation;
                if (o.oftenMoving) flags |= AgesVsmCasterFlags.OftenMoving;
            }
            var b = r.bounds;
            return new AgesVsmCasterInfo { Flags = flags, Invalidation = mode, BoundsCenter = b.center, BoundsRadius = b.extents.magnitude };
        }

        static void Write(IAgesVsmCasterRegistry registry, Renderer r, Entry e)
        {
            var record = AgesVsmGpuInstance.From(r.localToWorldMatrix, r.localBounds, e.Slot.PrimitiveIndex,
                AgesVsmH.AGES_VSM_INSTANCE_VALID | AgesVsmH.AGES_VSM_INSTANCE_CAST_SHADOW);
            registry.WriteInstances(e.Slot, new[] { record });
        }

        public void RecordRaster(RenderGraph rg, AgesVsmFrameContext ctx) { }
        public void Dispose() => _casters.Clear();
    }
}

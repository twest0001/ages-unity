// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Optional: compiled only when com.twest.ages.sdf is installed (versionDefine AGES_GI_SDF).
// Feeds the GI World the distance field of the scene's occluders: one volume that covers
// every occluder, sampled from the sdf scene. gi itself does not depend on sdf.
using Ages.Sdf;
using Unity.Collections;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Gi.Sdf
{
    [ExecuteAlways, DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [AddComponentMenu("AGES/Dynamic Global Illumination/Distance Field Bridge")]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiComponent.png")]
    public sealed class AgesGiSdfBridge : MonoBehaviour
    {
        [Tooltip("The GI World to feed. Empty: the GI World on this object, or the active one.")]
        [SerializeField] AgesGIWorld world;
        [Tooltip("Voxels per edge of the volume.")]
        [Range(16, 128)] public int resolution = 64;
        [Tooltip("Meters added around the occluders.")]
        [Min(0)] public float padding = 8;
        [Tooltip("Distances are clamped to this many meters.")]
        [Min(1)] public float maxDistance = 64;

        AgesGIWorld _hooked;
        Texture3D _texture;
        Bounds _bounds;
        Hash128 _built;
        bool _hasVolume;

        public bool HasVolume => _hasVolume;
        public Bounds VolumeBounds => _bounds;

        void OnEnable() => Hook();

        void OnDisable()
        {
            Unhook();
            Release();
        }

        void Update()
        {
            var wanted = world != null ? world : TryGetComponent<AgesGIWorld>(out var own) ? own : AgesGIWorld.Active;
            if (wanted != _hooked) { Unhook(); Hook(); }
        }

        void Hook()
        {
            _hooked = world != null ? world : TryGetComponent<AgesGIWorld>(out var own) ? own : AgesGIWorld.Active;
            if (_hooked != null) _hooked.DistanceFieldsRequested += OnRequested;
        }

        void Unhook()
        {
            if (_hooked != null) _hooked.DistanceFieldsRequested -= OnRequested;
            _hooked = null;
        }

        void Release()
        {
            if (_texture != null)
            {
                if (Application.isPlaying) Destroy(_texture); else DestroyImmediate(_texture);
            }
            _texture = null;
            _hasVolume = false;
            _built = default;
        }

        void OnRequested(Camera camera, AgesGiSceneData data)
        {
            Rebuild();
            if (!_hasVolume) return;
            data.DistanceFields[0] = _texture;
            data.DistanceFieldBounds[0] = _bounds;
            data.DistanceFieldCount = 1;
        }

        // The cheap part runs every frame: a hash of the occluders. The volume is sampled only when it changed.
        void Rebuild()
        {
            var sdf = SdfWorld.Active;
            if (sdf == null || !sdf.IsReady) return;
            var hash = new Hash128();
            bool any = false;
            var union = new Bounds();
            foreach (var o in SdfOccluder.All)
            {
                if (o == null || o.Asset == null || !o.Asset.HasData) continue;
                var m = o.transform.localToWorldMatrix;
                var local = o.Asset.Bounds;
                var b = new Bounds(m.MultiplyPoint3x4(local.center), Vector3.zero);
                for (int i = 0; i < 8; i++)
                    b.Encapsulate(m.MultiplyPoint3x4(local.center + Vector3.Scale(local.extents,
                        new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1))));
                if (!any) { union = b; any = true; } else union.Encapsulate(b);
                hash.Append(m.m03); hash.Append(m.m13); hash.Append(m.m23);
                hash.Append(m.m00); hash.Append(m.m11); hash.Append(m.m22); hash.Append(m.m01); hash.Append(m.m10);
                hash.Append(o.Asset.Revision);
                hash.Append(o.Asset.GetEntityId().GetHashCode());
            }
            hash.Append(resolution); hash.Append(padding); hash.Append(maxDistance);
            if (!any) { Release(); return; }
            if (_hasVolume && hash == _built) return;
            Sample(sdf, union);
            _built = hash;
        }

        void Sample(SdfWorld sdf, Bounds union)
        {
            float edge = Mathf.Max(union.size.x, Mathf.Max(union.size.y, union.size.z)) + 2 * padding;
            _bounds = new Bounds(union.center, Vector3.one * edge);
            int n = resolution;
            float voxel = edge / n;
            var points = new NativeArray<float3>(n * n * n, Allocator.TempJob);
            var results = new NativeArray<AgesSdfDistanceResult>(points.Length, Allocator.TempJob);
            try
            {
                Vector3 min = _bounds.min;
                for (int z = 0; z < n; z++)
                    for (int y = 0; y < n; y++)
                        for (int x = 0; x < n; x++)
                            points[x + n * (y + n * z)] = min + new Vector3(x + 0.5f, y + 0.5f, z + 0.5f) * voxel;
                sdf.ScheduleDistances(points, maxDistance, results).Complete();
                if (_texture == null || _texture.width != n)
                {
                    Release();
                    _texture = new Texture3D(n, n, n, TextureFormat.RFloat, false)
                    {
                        name = "AGES GI Distance Field", wrapMode = TextureWrapMode.Clamp, filterMode = FilterMode.Bilinear,
                        hideFlags = HideFlags.HideAndDontSave,
                    };
                }
                var values = new float[points.Length];
                for (int i = 0; i < values.Length; i++)
                    values[i] = results[i].instance.id != 0 ? Mathf.Clamp(results[i].distance, -maxDistance, maxDistance) : maxDistance;
                _texture.SetPixelData(values, 0);
                _texture.Apply(false);
                _hasVolume = true;
            }
            finally
            {
                points.Dispose();
                results.Dispose();
            }
        }
    }
}

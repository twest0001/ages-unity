// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>
    /// The scene's global illumination: registers every GI Object with ages_gi, keeps
    /// one view per camera and feeds the renderer feature. One per scene; the first
    /// enabled one is used.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [AddComponentMenu("AGES/Dynamic Global Illumination/GI World")]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiWorld.png")]
    public sealed unsafe partial class AgesGIWorld : MonoBehaviour, IAgesGiSource
    {
        [Tooltip("Budgets and shading. Empty: the library defaults.")] [SerializeField] AgesGIQuality quality;

        public AgesGIQuality Quality { get => quality; set => quality = value; }
        public static AgesGIWorld Active { get; private set; }

        /// <summary>
        /// Fill the distance field volumes of a frame (DistanceFields, bounds, count).
        /// Without any, world-space rays only ever reach the sky.
        /// </summary>
        public event Action<Camera, AgesGiSceneData> DistanceFieldsRequested;

        internal AgesGiScene Scene { get; private set; }
        internal Material CaptureMaterial { get; private set; }

        sealed class Entry
        {
            public AgesGiInstance Instance;
            public AgesGiMesh Mesh;
            public object MeshKey;
            public int MeshVersion;
            public bool TwoSided;
            public Matrix4x4 Transform;
            public bool IsStatic;   // marked Static: checked once per StaticSyncInterval frames, it cannot move
            public int Phase;
        }

        /// <summary>Static objects already in the scene are re-read for changes once per this many frames.</summary>
        public static int StaticSyncInterval = 16;
        int _syncs;

        sealed class MeshEntry
        {
            public AgesGiMesh Mesh;
            public int Users;
        }

        readonly Dictionary<AgesGIObject, Entry> _objects = new Dictionary<AgesGIObject, Entry>();
        readonly Dictionary<ulong, AgesGIObject> _byInstance = new Dictionary<ulong, AgesGIObject>();
        readonly Dictionary<(object, int), MeshEntry> _meshes = new Dictionary<(object, int), MeshEntry>();
        readonly Dictionary<Camera, AgesGiViewState> _views = new Dictionary<Camera, AgesGiViewState>();
        readonly HashSet<object> _failed = new HashSet<object>();
        readonly List<AgesGIObject> _gone = new List<AgesGIObject>();
        readonly List<Camera> _deadCameras = new List<Camera>();
        bool _hasScene;
        int _syncedFrame = -1;

        public int InstanceCount => _objects.Count;
        public int MeshCount => _meshes.Count;

        internal bool TryGetObject(ulong instance, out AgesGIObject obj) => _byInstance.TryGetValue(instance, out obj);

        void OnEnable()
        {
            if (Active != null && Active != this) return;
            Active = this;
            AgesGi.Source = this;
            var shader = Resources.Load<Shader>("AgesGiCapture");
            if (shader != null) CaptureMaterial = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
            AgesGIRendererFeature.ProbePointsReady += OnProbePoints;
            GiSystem.Handle.Closed += Forget;
            AutomaticEnable();
        }

        void OnDisable()
        {
            if (Active != this) return;
            AutomaticDisable();
            AgesGIRendererFeature.ProbePointsReady -= OnProbePoints;
            GiSystem.Handle.Closed -= Forget;
            ReleaseAll(true);
            if (CaptureMaterial != null)
            {
                if (Application.isPlaying) Destroy(CaptureMaterial); else DestroyImmediate(CaptureMaterial);
            }
            if (ReferenceEquals(AgesGi.Source, this)) AgesGi.Source = null;
            Active = null;
        }

        void Forget() => ReleaseAll(false);

        void ReleaseAll(bool native)
        {
            native &= _hasScene && GiSystem.Handle.IsAttached;
            foreach (var view in _views.Values) view.Release(native);
            _views.Clear();
            if (native)
            {
                var api = GiSystem.Handle.Api;
                void* ctx = GiSystem.Handle.Context;
                AgesCore.Check(api.scene_destroy(ctx, Scene), "scene_destroy"); // instances go with it
                foreach (var mesh in _meshes.Values) AgesCore.Check(api.mesh_release(ctx, mesh.Mesh), "mesh_release");
            }
            _objects.Clear();
            _byInstance.Clear();
            _meshes.Clear();
            _failed.Clear();
            _hasScene = false;
            _syncedFrame = -1;
        }

        /// <summary>Call after materials changed in a way the cards should show.</summary>
        public void RecaptureAll() => AddFrameFlags(AgesGiH.AGES_GI_FRAME_RECAPTURE_ALL);

        /// <summary>Call after lights jumped, so lighting does not fade over from the old state.</summary>
        public void InvalidateLighting() => AddFrameFlags(AgesGiH.AGES_GI_FRAME_LIGHTING_CHANGED);

        void AddFrameFlags(uint flags)
        {
            foreach (var view in _views.Values) view.AddFrameFlags(flags);
        }

        internal void RequestDistanceFields(Camera camera, AgesGiSceneData data) =>
            DistanceFieldsRequested?.Invoke(camera, data);

        void OnProbePoints(Camera camera, Vector3[] points)
        {
            if (_views.TryGetValue(camera, out var view)) view.SetProbePoints(points);
        }

        public bool TryGetFrame(Camera camera, out AgesGiSceneData data)
        {
            data = null;
            if (!GiSystem.TryOpen()) return false;
            try
            {
                EnsureScene();
                if (!Application.isPlaying || _syncedFrame != Time.renderedFrameCount)
                {
                    _syncedFrame = Time.renderedFrameCount;
                    UpdateAutomatic();
                    Sync();
                    PruneViews();
                }
                if (_objects.Count == 0) return false;
                if (!_views.TryGetValue(camera, out var view)) _views[camera] = view = new AgesGiViewState(this, camera);
                return view.TryUpdate(out data);
            }
            catch (Exception e)
            {
                Debug.LogException(e, this);
                return false;
            }
        }

        public IEnumerable<AgesGiViewInfo> Views()
        {
            if (!_hasScene || !GiSystem.Handle.IsAttached) yield break;
            foreach (var view in _views.Values)
                if (view.TryGetInfo(out var info)) yield return info;
        }

        void EnsureScene()
        {
            if (_hasScene) return;
            AgesGiScene scene;
            AgesCore.Check(GiSystem.Handle.Api.scene_create(GiSystem.Handle.Context, &scene), "scene_create");
            Scene = scene;
            _hasScene = true;
        }

        void PruneViews()
        {
            _deadCameras.Clear();
            foreach (var camera in _views.Keys)
                if (camera == null) _deadCameras.Add(camera);
            foreach (var camera in _deadCameras)
            {
                _views[camera].Release(true);
                _views.Remove(camera);
            }
        }

        // ---- scene objects ----------------------------------------------------

        static (object, int) KeyOf(AgesGIObject obj) =>
            obj.cardSet != null ? ((object)obj.cardSet, obj.cardSet.Version) : (obj.Mesh, obj.twoSided ? 1 : 0);

        static AgesTransform ToNative(Transform t)
        {
            Quaternion r = t.rotation;
            Vector3 p = t.position, s = t.lossyScale;
            return new AgesTransform
            {
                rot = new AgesQuat { x = r.x, y = r.y, z = r.z, w = r.w },
                pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
            };
        }

        void Sync()
        {
            _gone.Clear();
            _syncs++;
            foreach (var pair in _objects)
            {
                var obj = pair.Key;
                var e = pair.Value;
                if (e.IsStatic && StaticSyncInterval > 1 && obj != null && (_syncs + e.Phase) % StaticSyncInterval != 0) continue;
                if (obj == null || !obj.isActiveAndEnabled || !obj.Renderer.enabled || obj.Mesh == null ||
                    !KeyOf(obj).Equals((e.MeshKey, e.MeshVersion)) || obj.twoSided != e.TwoSided)
                    _gone.Add(obj);
            }
            foreach (var obj in _gone) Remove(obj);

            var api = GiSystem.Handle.Api;
            void* ctx = GiSystem.Handle.Context;
            foreach (var obj in AgesGIObject.Enabled)
            {
                if (_objects.TryGetValue(obj, out var known) && known.IsStatic && StaticSyncInterval > 1 && (_syncs + known.Phase) % StaticSyncInterval != 0)
                    continue;
                if (!obj.Renderer.enabled || obj.Mesh == null) continue;
                Matrix4x4 matrix = obj.transform.localToWorldMatrix;
                if (_objects.TryGetValue(obj, out var e))
                {
                    if (e.Transform == matrix) continue;
                    var update = new AgesGiInstanceUpdate { instance = e.Instance, transform = ToNative(obj.transform) };
                    AgesCore.Check(api.instances_update(ctx, &update, 1), "instances_update");
                    e.Transform = matrix;
                    continue;
                }
                var key = KeyOf(obj);
                if (!TryAcquireMesh(obj, key, out var mesh)) continue;
                var desc = new AgesGiInstanceDesc
                {
                    mesh = mesh,
                    transform = ToNative(obj.transform),
                    flags = obj.twoSided ? AgesGiH.AGES_GI_INSTANCE_TWO_SIDED : 0,
                };
                AgesGiInstance instance;
                AgesCore.Check(api.instances_create(ctx, Scene, &desc, 1, &instance), "instances_create");
                _objects[obj] = new Entry
                {
                    Instance = instance, Mesh = mesh, MeshKey = key.Item1, MeshVersion = key.Item2,
                    TwoSided = obj.twoSided, Transform = matrix, IsStatic = obj.gameObject.isStatic, Phase = _objects.Count,
                };
                _byInstance[instance.id] = obj;
            }
        }

        bool TryAcquireMesh(AgesGIObject obj, (object, int) key, out AgesGiMesh mesh)
        {
            mesh = default;
            if (_meshes.TryGetValue(key, out var shared))
            {
                shared.Users++;
                mesh = shared.Mesh;
                return true;
            }
            if (_failed.Contains(key.Item1)) return false;

            AgesGiCard[] cards;
            string error = null;
            if (obj.cardSet != null && obj.cardSet.CardCount > 0) cards = obj.cardSet.Cards();
            else if (!AgesGICardSet.TryBuild(obj.Mesh, 12, obj.twoSided, 0, out cards, out error))
            {
                _failed.Add(key.Item1);
                Debug.LogWarning($"[ages:gi] {obj.name}: {error}", obj);
                return false;
            }
            if (cards.Length == 0) { _failed.Add(key.Item1); return false; }

            AgesGiMesh registered;
            fixed (AgesGiCard* p = cards)
            {
                var view = new AgesCview { data = p, count = (ulong)cards.Length, stride = (uint)sizeof(AgesGiCard) };
                AgesCore.Check(GiSystem.Handle.Api.mesh_register(GiSystem.Handle.Context, &view, &registered), "mesh_register");
            }
            _meshes[key] = new MeshEntry { Mesh = registered, Users = 1 };
            mesh = registered;
            return true;
        }

        void Remove(AgesGIObject obj)
        {
            var e = _objects[obj];
            var api = GiSystem.Handle.Api;
            void* ctx = GiSystem.Handle.Context;
            AgesGiInstance instance = e.Instance;
            AgesCore.Check(api.instances_destroy(ctx, &instance, 1), "instances_destroy");
            _byInstance.Remove(e.Instance.id);
            _objects.Remove(obj);
            var key = (e.MeshKey, e.MeshVersion);
            if (_meshes.TryGetValue(key, out var shared) && --shared.Users == 0)
            {
                AgesCore.Check(api.mesh_release(ctx, shared.Mesh), "mesh_release");
                _meshes.Remove(key);
            }
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>Shows a world's agents: pooled prefabs near the viewer, instanced meshes further out.</summary>
    [AddComponentMenu("AGES/Crowd/Crowd Presenter")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed class CrowdPresenter : MonoBehaviour
    {
        [Tooltip("Crowd world whose agents are shown.")]
        public CrowdWorld world;
        [Tooltip("Prefab used for agents shown at high detail.")]
        public GameObject highPrefab;
        [Tooltip("Prefab used for agents shown at low detail.")]
        public GameObject lowPrefab;
        [Tooltip("Mesh drawn by instancing for agents shown as instances.")]
        public Mesh instanceMesh;
        [Tooltip("Material used to draw the instanced mesh.")]
        public Material instanceMaterial;
        [Tooltip("Where the instanced mesh sits relative to the agent's feet.")] public Vector3 instanceOffset;
        [Tooltip("Scale of the instanced mesh in each axis.")]
        public Vector3 instanceScale = Vector3.one;

        struct Shown { public GameObject go; public uint representation, generation; }

        Shown[] _shown = new Shown[0];
        readonly Stack<GameObject> _high = new Stack<GameObject>();
        readonly Stack<GameObject> _low = new Stack<GameObject>();
        readonly Matrix4x4[] _batch = new Matrix4x4[1023];

        void OnEnable() { if (world != null) world.FrameFinished += Present; }
        void OnDisable()
        {
            if (world != null) world.FrameFinished -= Present;
            for (int i = 0; i < _shown.Length; i++) Release(ref _shown[i]);
        }

        void Present(CrowdWorld w)
        {
            int count = w.SlotCount;
            if (_shown.Length < count) System.Array.Resize(ref _shown, Mathf.NextPowerOfTwo(count));
            var poses = w.Poses;
            var slots = w.Slots;
            int instances = 0;
            bool canInstance = instanceMesh != null && instanceMaterial != null;
            for (int i = 0; i < _shown.Length; i++)
            {
                uint rep = 0, generation = 0;
                if (i < count && slots[i].flags != 0) { rep = slots[i].representation; generation = slots[i].generation; }
                ref var s = ref _shown[i];
                if (s.go != null && (s.representation != rep || s.generation != generation)) Release(ref s);
                if (rep == AgesCrowdH.AGES_CROWD_REP_NONE) continue;

                var t = poses[i];
                var position = new Vector3(t.pos.x, t.pos.y, t.pos.z);
                var rotation = new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
                if (rep == AgesCrowdH.AGES_CROWD_REP_INSTANCE)
                {
                    if (!canInstance) continue;
                    _batch[instances++] = Matrix4x4.TRS(position + rotation * instanceOffset, rotation, instanceScale);
                    if (instances == _batch.Length) instances = Flush(instances);
                    continue;
                }
                if (s.go == null)
                {
                    bool high = rep == AgesCrowdH.AGES_CROWD_REP_ACTOR_HIGH;
                    var pool = high ? _high : _low;
                    var prefab = high ? highPrefab : lowPrefab;
                    if (pool.Count > 0) { s.go = pool.Pop(); s.go.SetActive(true); }
                    else if (prefab != null) s.go = Instantiate(prefab, transform);
                    else continue;
                    s.representation = rep;
                    s.generation = generation;
                }
                s.go.transform.SetPositionAndRotation(position, rotation);
            }
            Flush(instances);
        }

        int Flush(int n)
        {
            if (n > 0) Graphics.RenderMeshInstanced(new RenderParams(instanceMaterial), instanceMesh, 0, _batch, n);
            return 0;
        }

        void Release(ref Shown s)
        {
            if (s.go == null) return;
            s.go.SetActive(false);
            (s.representation == AgesCrowdH.AGES_CROWD_REP_ACTOR_HIGH ? _high : _low).Push(s.go);
            s.go = null;
        }
    }
}

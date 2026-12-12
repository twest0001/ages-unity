// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Envq;
using UnityEngine;
using UnityEngine.AI;

namespace Ages.Samples.EnvQueries
{
    /// <summary>
    /// The sample's ground and cover walls, with a NavMesh built from them when
    /// the object is enabled, so the scene needs no baked data.
    /// </summary>
    [ExecuteAlways]
    public sealed class SampleArena : MonoBehaviour
    {
        public float size = 40f;
        NavMeshData _data;
        NavMeshDataInstance _instance;

        void OnEnable() => Build();

        void OnDisable()
        {
            _instance.Remove();
            _data = null;
        }

        /// <summary>Creates the ground and walls as children (once).</summary>
        public void Populate()
        {
            if (transform.childCount > 0) return;
            Box("Ground", new Vector3(0, -0.5f, 0), new Vector3(size, 1f, size));
            Box("Wall North", new Vector3(0, 1.5f, 6), new Vector3(8, 3, 1));
            Box("Wall East", new Vector3(7, 1.5f, -2), new Vector3(1, 3, 7));
            Box("Wall West", new Vector3(-8, 1.5f, 1), new Vector3(1, 3, 5));
            Box("Crate", new Vector3(-2, 1f, -7), new Vector3(3, 2, 3));
        }

        void Box(string name, Vector3 center, Vector3 extents)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetParent(transform, false);
            go.transform.localPosition = center;
            go.transform.localScale = extents;
        }

        public void Build()
        {
            _instance.Remove();
            Physics.SyncTransforms();
            var sources = new List<NavMeshBuildSource>();
            NavMeshBuilder.CollectSources(transform, ~0, NavMeshCollectGeometry.PhysicsColliders, 0,
                new List<NavMeshBuildMarkup>(), sources);
            if (sources.Count == 0) return;
            var bounds = new Bounds(Vector3.zero, new Vector3(size + 2f, 12f, size + 2f));
            _data = NavMeshBuilder.BuildNavMeshData(NavMesh.GetSettingsByID(0), sources, bounds,
                transform.position, Quaternion.identity);
            if (_data != null) _instance = NavMesh.AddNavMeshData(_data);
        }
    }
}

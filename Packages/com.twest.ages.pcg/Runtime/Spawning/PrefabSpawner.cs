// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Ages.Pcg
{
    /// <summary>
    /// Instantiates the prefabs of prefab batches, pooled, a limited number per
    /// frame, grouped under one hidden parent per cell. Nothing is saved.
    /// </summary>
    public sealed class PrefabSpawner : IDisposable
    {
        sealed class Batch
        {
            public ulong generator;
            public AgesPcgCellKey cell;
            public GameObject prefab;
            public AgesTransform[] transforms;
            public readonly List<GameObject> objects = new List<GameObject>();
            public int placed;
            public bool queued;
        }

        readonly Dictionary<ulong, Batch> _batches = new Dictionary<ulong, Batch>();
        readonly Dictionary<GameObject, Stack<GameObject>> _pool = new Dictionary<GameObject, Stack<GameObject>>();
        readonly Dictionary<(ulong, int, int, int, uint), (Transform parent, int batches)> _cells =
            new Dictionary<(ulong, int, int, int, uint), (Transform, int)>();
        readonly Queue<Batch> _queue = new Queue<Batch>();
        readonly Dictionary<ulong, Transform> _roots = new Dictionary<ulong, Transform>();
        readonly Scene _scene;
        Transform _poolRoot;

        public bool ShowInHierarchy;
        public int BatchCount => _batches.Count;
        /// <summary>Objects placed in the scene (not the pooled ones).</summary>
        public int ObjectCount { get; private set; }
        public bool HasPending => _queue.Count > 0;

        public PrefabSpawner(Scene scene) => _scene = scene;

        HideFlags Flags => ShowInHierarchy ? HideFlags.DontSave : HideFlags.HideAndDontSave;

        /// <summary>Positions of a batch's placed objects (for tools and tests).</summary>
        public IEnumerable<GameObject> Objects(ulong batchId)
        {
            if (!_batches.TryGetValue(batchId, out var b)) yield break;
            foreach (var o in b.objects) yield return o;
        }

        public IEnumerable<ulong> BatchIds => _batches.Keys;

        public void Set(ulong batchId, ulong generator, AgesPcgCellKey cell, GameObject prefab, NativeArray<AgesTransform> transforms)
        {
            if (prefab == null) { Remove(batchId); return; }
            if (!_batches.TryGetValue(batchId, out var b))
            {
                b = new Batch { generator = generator, cell = cell };
                _batches.Add(batchId, b);
                Cell(b, +1);
            }
            if (b.prefab != prefab) Return(b, 0);
            b.prefab = prefab;
            b.transforms = transforms.ToArray();
            Return(b, b.transforms.Length);
            b.placed = 0; // kept objects are moved to their new transforms
            if (!b.queued) { b.queued = true; _queue.Enqueue(b); }
        }

        public void Remove(ulong batchId)
        {
            if (!_batches.TryGetValue(batchId, out var b)) return;
            Return(b, 0);
            b.transforms = Array.Empty<AgesTransform>();
            Cell(b, -1);
            _batches.Remove(batchId);
        }

        /// <summary>Places up to `budget` objects.</summary>
        public void Tick(int budget)
        {
            while (budget > 0 && _queue.Count > 0)
            {
                var b = _queue.Peek();
                if (b.placed >= b.transforms.Length)
                {
                    b.queued = false;
                    _queue.Dequeue();
                    continue;
                }
                var t = b.transforms[b.placed];
                GameObject o;
                if (b.placed < b.objects.Count) o = b.objects[b.placed];
                else
                {
                    o = Take(b.prefab, CellParent(b));
                    b.objects.Add(o);
                    ObjectCount++;
                }
                if (o != null)
                {
                    o.transform.SetPositionAndRotation(new Vector3(t.pos.x, t.pos.y, t.pos.z),
                                                       new Quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w));
                    o.transform.localScale = Vector3.Scale(b.prefab.transform.localScale, new Vector3(t.scale.x, t.scale.y, t.scale.z));
                }
                b.placed++;
                budget--;
            }
        }

        GameObject Take(GameObject prefab, Transform parent)
        {
            if (_pool.TryGetValue(prefab, out var stack))
                while (stack.Count > 0)
                {
                    var pooled = stack.Pop();
                    if (pooled == null) continue;
                    pooled.transform.SetParent(parent, false);
                    pooled.SetActive(true);
                    return pooled;
                }
            var o = UnityEngine.Object.Instantiate(prefab, parent);
            o.name = prefab.name;
            foreach (var child in o.GetComponentsInChildren<Transform>(true)) child.gameObject.hideFlags = Flags;
            o.SetActive(true);
            return o;
        }

        // Returns objects [keep, count) to the pool.
        void Return(Batch b, int keep)
        {
            for (int i = b.objects.Count - 1; i >= keep; i--)
            {
                var o = b.objects[i];
                b.objects.RemoveAt(i);
                ObjectCount--;
                if (o == null || b.prefab == null) continue;
                o.SetActive(false);
                o.transform.SetParent(PoolRoot(), false);
                if (!_pool.TryGetValue(b.prefab, out var stack)) _pool.Add(b.prefab, stack = new Stack<GameObject>());
                stack.Push(o);
            }
            b.placed = Mathf.Min(b.placed, b.objects.Count);
        }

        Transform NewParent(string name, Transform parent)
        {
            var go = new GameObject(name) { hideFlags = Flags };
            if (parent != null) go.transform.SetParent(parent, false);
            else if (_scene.IsValid() && _scene.isLoaded) SceneManager.MoveGameObjectToScene(go, _scene);
            return go.transform;
        }

        Transform PoolRoot() => _poolRoot != null ? _poolRoot : _poolRoot = NewParent("Procedural Pool", null);

        static (ulong, int, int, int, uint) Key(Batch b) => (b.generator, b.cell.x, b.cell.y, b.cell.z, b.cell.grid_m);

        void Cell(Batch b, int delta)
        {
            var key = Key(b);
            _cells.TryGetValue(key, out var c);
            c.batches += delta;
            if (c.batches > 0) { _cells[key] = c; return; }
            if (c.parent != null) Destroy(c.parent.gameObject);
            _cells.Remove(key);
        }

        Transform CellParent(Batch b)
        {
            var key = Key(b);
            var c = _cells[key];
            if (c.parent != null) return c.parent;
            if (!_roots.TryGetValue(b.generator, out var root) || root == null)
                _roots[b.generator] = root = NewParent("Procedural Output", null);
            c.parent = NewParent($"cell {b.cell.x},{b.cell.y},{b.cell.z}", root);
            _cells[key] = c;
            return c.parent;
        }

        static void Destroy(UnityEngine.Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(o);
            else UnityEngine.Object.DestroyImmediate(o);
        }

        public void Clear()
        {
            foreach (var root in _roots.Values)
                if (root != null) Destroy(root.gameObject);
            if (_poolRoot != null) Destroy(_poolRoot.gameObject);
            _roots.Clear();
            _cells.Clear();
            _batches.Clear();
            _pool.Clear();
            _queue.Clear();
            ObjectCount = 0;
        }

        public void Dispose() => Clear();
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Automatic objects: every qualifying MeshRenderer takes part in GI without a GI Object being
// added by hand. Members are hidden, unsaved GI Object components, so scenes stay clean and
// builds create them at load. Updates are incremental: the editor reports exactly which objects
// changed (ObjectChangeEvents), and a throttled scan finds objects created at runtime.
using System.Collections.Generic;
using UnityEngine;
#if UNITY_EDITOR
using UnityEditor;
#endif

namespace Ages.Gi
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed unsafe partial class AgesGIWorld
    {
        [Tooltip("Every enabled mesh renderer that qualifies takes part in GI, and stays current as objects are added, removed or changed. Turn it off to add GI Objects by hand.")]
        [SerializeField] bool automaticObjects;
        [Tooltip("Only renderers on these layers qualify.")]
        [SerializeField] LayerMask automaticLayers = ~0;
        [Tooltip("Editor only: ignore objects that are not marked Contribute GI (static). Builds cannot read static flags and use every qualifying object.")]
        [SerializeField] bool automaticStaticOnly;
        [Tooltip("Renderers whose bounds are smaller than this many meters across are skipped.")]
        [SerializeField, Min(0)] float automaticMinSize = 0.1f;
        [Tooltip("Seconds between scans for objects created at runtime. The editor reports changes at once.")]
        [SerializeField, Min(0.1f)] float automaticScanSeconds = 1f;

        readonly Dictionary<EntityId, AgesGIObject> _auto = new Dictionary<EntityId, AgesGIObject>();
        readonly HashSet<EntityId> _pending = new HashSet<EntityId>();
        readonly List<EntityId> _dead = new List<EntityId>();
        readonly List<MeshRenderer> _buffer = new List<MeshRenderer>();
        bool _autoRunning, _fullScan, _scanning;
        float _nextScan, _pendingDue;
        int _cursor, _scanAt;
        readonly List<MeshRenderer> _scanList = new List<MeshRenderer>();
        readonly List<EntityId> _work = new List<EntityId>();
        // Editor: changes wait until edits stop, and every update spends at most this long on them (a batch edit never blocks).
        const float EditorQuietSeconds = 0.5f;
        const double SliceMs = 3.0;

        /// <summary>Hidden members are the ones this world added; explicit GI Objects are never touched.</summary>
        public bool AutomaticObjects
        {
            get => automaticObjects;
            set
            {
                if (automaticObjects == value) return;
                automaticObjects = value;
                if (isActiveAndEnabled && Active == this) { AutomaticDisable(); AutomaticEnable(); }
            }
        }

        public LayerMask AutomaticLayers { get => automaticLayers; set { automaticLayers = value; MarkFullScan(); } }
        public float AutomaticMinSize { get => automaticMinSize; set { automaticMinSize = value; MarkFullScan(); } }
        public bool AutomaticStaticOnly { get => automaticStaticOnly; set { automaticStaticOnly = value; MarkFullScan(); } }

        /// <summary>How many renderers this world added.</summary>
        public int AutomaticCount => _auto.Count;

        void Reset() => automaticObjects = true; // new GI Worlds start in automatic mode

        void OnValidate()
        {
            automaticScanSeconds = Mathf.Max(0.1f, automaticScanSeconds);
            if (_autoRunning != (automaticObjects && isActiveAndEnabled && Active == this))
            {
                if (_autoRunning) AutomaticDisable();
                else if (isActiveAndEnabled) AutomaticEnable();
            }
            else if (_autoRunning) MarkFullScan();
        }

        void AutomaticEnable()
        {
            if (!automaticObjects || _autoRunning) return;
            _autoRunning = true;
            _fullScan = true;
#if UNITY_EDITOR
            ObjectChangeEvents.changesPublished += OnChangesPublished;
#endif
            UpdateAutomatic();
        }

        void AutomaticDisable()
        {
            if (!_autoRunning) return;
            _autoRunning = false;
#if UNITY_EDITOR
            ObjectChangeEvents.changesPublished -= OnChangesPublished;
#endif
            foreach (var member in _auto.Values) DestroyMember(member);
            _auto.Clear();
            _pending.Clear();
        }

        void MarkFullScan() => _fullScan = true;

        /// <summary>Tells the world that a GameObject (or one of its renderers) was added or changed.</summary>
        public void NotifyChanged(GameObject go)
        {
            if (_autoRunning && go != null) _pending.Add(go.GetEntityId());
        }

        /// <summary>
        /// Applies queued changes and, at most once per scan interval, looks for new renderers.
        /// Called each frame the world renders; cost follows what changed, not the scene size.
        /// </summary>
        public void UpdateAutomatic(bool scanNow = false)
        {
            if (!_autoRunning) return;
            float now = Time.realtimeSinceStartup;
            bool settling = !scanNow && Application.isEditor && !Application.isPlaying && now < _pendingDue;
            if (settling) return; // an edit is still going on
            long start = System.Diagnostics.Stopwatch.GetTimestamp();
            double limit = scanNow ? double.MaxValue : SliceMs;
            bool Over() => (System.Diagnostics.Stopwatch.GetTimestamp() - start) * 1000.0 / System.Diagnostics.Stopwatch.Frequency >= limit;

            if (_pending.Count > 0)
            {
                _work.Clear();
                _work.AddRange(_pending);
                for (int i = 0; i < _work.Count; i++)
                {
#if UNITY_EDITOR
                    var go = EditorUtility.EntityIdToObject(_work[i]) as GameObject;
#else
                    GameObject go = null;
#endif
                    _pending.Remove(_work[i]);
                    if (go != null) EvaluateTree(go);
                    if (Over()) break;
                }
                _work.Clear();
                if (_pending.Count > 0) return; // the rest next update
            }
            if (_fullScan)
            {
                _fullScan = false;
                foreach (var existing in Object.FindObjectsByType<AgesGIObject>(FindObjectsInactive.Include))
                    if ((existing.hideFlags & HideFlags.DontSave) != 0) // survived a script reload: adopt it
                        _auto[existing.Renderer != null ? existing.Renderer.GetEntityId() : existing.GetEntityId()] = existing;
                _scanList.Clear();
                _scanList.AddRange(Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Exclude));
                _scanAt = 0;
                _scanning = true;
            }
            if (_scanning)
            {
                while (_scanAt < _scanList.Count)
                {
                    Evaluate(_scanList[_scanAt++]);
                    if (Over()) return; // continue next update
                }
                _scanning = false;
                _scanList.Clear();
                Revalidate(int.MaxValue);
                _nextScan = now + automaticScanSeconds;
                return;
            }
            if (scanNow || now >= _nextScan)
            {
                _nextScan = now + automaticScanSeconds;
                ScanNew();
                Revalidate(2048);
            }
        }

        // A scan after the first one only has to look at renderers it has not seen.
        void ScanNew()
        {
            foreach (var r in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Exclude))
                if (!_auto.ContainsKey(r.GetEntityId())) Evaluate(r);
        }

        void EvaluateTree(GameObject root)
        {
            _buffer.Clear();
            root.GetComponentsInChildren(true, _buffer);
            foreach (var r in _buffer) Evaluate(r);
            _buffer.Clear();
        }

        // Members that stopped qualifying (layer, size, static flag, opt-out) or were destroyed.
        void Revalidate(int budget)
        {
            if (_auto.Count == 0) return;
            _dead.Clear();
            int n = 0, skip = _cursor;
            foreach (var pair in _auto)
            {
                if (pair.Value == null) { _dead.Add(pair.Key); continue; }
                if (skip > 0) { skip--; continue; }
                if (n++ >= budget) break;
                var r = pair.Value.Renderer;
                if (r == null || !Qualifies(r)) _dead.Add(pair.Key);
            }
            _cursor = n >= budget ? _cursor + n : 0;
            foreach (var id in _dead)
            {
                if (_auto.TryGetValue(id, out var member)) DestroyMember(member);
                _auto.Remove(id);
            }
        }

        void Evaluate(MeshRenderer r)
        {
            if (r == null) return;
            var id = r.GetEntityId();
            bool has = _auto.TryGetValue(id, out var member) && member != null;
            if (Qualifies(r))
            {
                if (has) return;
                var existing = r.GetComponent<AgesGIObject>();
                if (existing != null)
                {
                    if ((existing.hideFlags & HideFlags.DontSave) != 0) _auto[id] = existing; // ours, adopted
                    return; // an explicit GI Object already covers it
                }
                var added = r.gameObject.AddComponent<AgesGIObject>();
                added.hideFlags = HideFlags.HideAndDontSave;
                _auto[id] = added;
            }
            else if (has)
            {
                DestroyMember(member);
                _auto.Remove(id);
            }
        }

        bool Qualifies(MeshRenderer r)
        {
            var go = r.gameObject;
            if (!r.enabled || !go.activeInHierarchy) return false;
            if ((automaticLayers.value & (1 << go.layer)) == 0) return false;
            if ((go.hideFlags & (HideFlags.DontSave | HideFlags.HideInHierarchy)) != 0) return false;
            if (r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.ShadowsOnly) return false;
            if (!r.TryGetComponent<MeshFilter>(out var filter) || filter.sharedMesh == null) return false;
            if (!Application.isEditor && !filter.sharedMesh.isReadable) return false; // players cannot build its cards
            if (automaticMinSize > 0 && r.bounds.size.sqrMagnitude < automaticMinSize * automaticMinSize) return false;
            for (var t = go.transform; t != null; t = t.parent)
                if (t.TryGetComponent<AgesGIOptOut>(out var opt) && (t == go.transform || opt.includeChildren)) return false;
#if UNITY_EDITOR
            if (automaticStaticOnly && !GameObjectUtility.AllStaticEditorFlagsSet(go, StaticEditorFlags.ContributeGI)) return false;
#endif
            return true;
        }

        static void DestroyMember(AgesGIObject member)
        {
            if (member == null) return;
            if (Application.isPlaying) Destroy(member); else DestroyImmediate(member);
        }

#if UNITY_EDITOR
        void OnChangesPublished(ref ObjectChangeEventStream stream)
        {
            for (int i = 0; i < stream.length; i++)
            {
                switch (stream.GetEventType(i))
                {
                    case ObjectChangeKind.CreateGameObjectHierarchy:
                        stream.GetCreateGameObjectHierarchyEvent(i, out var created);
                        _pending.Add(created.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructure:
                        stream.GetChangeGameObjectStructureEvent(i, out var structure);
                        _pending.Add(structure.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectStructureHierarchy:
                        stream.GetChangeGameObjectStructureHierarchyEvent(i, out var hierarchy);
                        _pending.Add(hierarchy.entityId);
                        break;
                    case ObjectChangeKind.ChangeGameObjectOrComponentProperties:
                        stream.GetChangeGameObjectOrComponentPropertiesEvent(i, out var props);
                        var target = EditorUtility.EntityIdToObject(props.entityId);
                        if (target is Component c && c != null) _pending.Add(c.gameObject.GetEntityId());
                        else if (target is GameObject g) _pending.Add(g.GetEntityId());
                        break;
                    case ObjectChangeKind.ChangeGameObjectParent:
                        stream.GetChangeGameObjectParentEvent(i, out var parent);
                        _pending.Add(parent.entityId);
                        break;
                    case ObjectChangeKind.DestroyGameObjectHierarchy:
                    case ObjectChangeKind.ChangeScene:
                    case ObjectChangeKind.UpdatePrefabInstances:
                        _nextScan = 0; // the next frame prunes the dead and looks for new objects
                        break;
                }
            }
            if (stream.length > 0) _pendingDue = Time.realtimeSinceStartup + EditorQuietSeconds;
        }
#endif
    }
}

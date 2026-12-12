// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>
    /// The proxy objects of the loaded proxy cells, by proxy index. A proxy is an
    /// inactive child of its cell's root; it is looked up the first time it is
    /// needed, so nothing has to survive a script reload.
    /// </summary>
    public sealed class ProxyRegistry
    {
        struct Proxy
        {
            public GameObject go;
            public Renderer[] renderers;
        }

        readonly IReadOnlyList<ProxyEntry> _entries;
        readonly Func<int, GameObject> _root;
        readonly Proxy[] _proxies;
        readonly HashSet<int> _missing = new HashSet<int>();

        /// <param name="cellRoot">Cell index to its root object, or null while not loaded.</param>
        public ProxyRegistry(IReadOnlyList<ProxyEntry> entries, Func<int, GameObject> cellRoot)
        {
            _entries = entries;
            _root = cellRoot;
            _proxies = new Proxy[entries?.Count ?? 0];
        }

        public int Count => _proxies.Length;

        public int SourceCell(int proxy) => (uint)proxy < (uint)_proxies.Length ? _entries[proxy].sourceCell : -1;
        public int ProxyCell(int proxy) => (uint)proxy < (uint)_proxies.Length ? _entries[proxy].proxyCell : -1;

        /// <summary>The proxy's object if its cell is loaded.</summary>
        public GameObject Find(int proxy)
        {
            if ((uint)proxy >= (uint)_proxies.Length) return null;
            if (_proxies[proxy].go != null) return _proxies[proxy].go;
            var root = _root(_entries[proxy].proxyCell);
            if (root == null) return null;
            foreach (var found in root.GetComponentsInChildren<StreamProxy>(true))
            {
                int i = found.proxyIndex;
                if ((uint)i >= (uint)_proxies.Length || _proxies[i].go != null) continue;
                _proxies[i] = new Proxy { go = found.gameObject, renderers = found.GetComponentsInChildren<Renderer>(true) };
            }
            if (_proxies[proxy].go == null && _missing.Add(proxy))
                Debug.LogWarning($"[ages stream] proxy {proxy} is not in its cell's scene; rebuild the proxies");
            return _proxies[proxy].go;
        }

        void Set(int proxy, bool active, bool hidden)
        {
            var go = Find(proxy);
            if (go == null) return;
            foreach (var r in _proxies[proxy].renderers)
                if (r != null) r.forceRenderingOff = hidden;
            go.SetActive(active);
        }

        /// <summary>Render-ready (meshes and textures in memory) but not drawn.</summary>
        public void Warmup(int proxy) => Set(proxy, true, true);
        public void Show(int proxy) => Set(proxy, true, false);
        public void Hide(int proxy) => Set(proxy, false, false);

        /// <summary>A proxy cell is being deactivated: its proxies start hidden next time.</summary>
        public void HideCell(int cell)
        {
            for (int i = 0; i < _proxies.Length; i++)
                if (_entries[i].proxyCell == cell && _proxies[i].go != null) _proxies[i].go.SetActive(false);
        }
    }
}

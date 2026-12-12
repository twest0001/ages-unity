// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Replay
{
    [Serializable]
    public struct ReplayProxyEntry
    {
        [Tooltip("The class key recorded in the file.")]
        public ulong classKey;
        [Tooltip("The class name, used when a key has no entry.")]
        public string className;
        [Tooltip("Instantiated for objects of this class during playback.")]
        public GameObject proxy;
        [Tooltip("The prefab the proxy was generated from.")]
        public GameObject source;
        [Tooltip("Channel layout the proxy was generated for.")]
        public string layout;
    }

    /// <summary>Class key to proxy prefab: what playback instantiates for each recorded object.</summary>
    [CreateAssetMenu(menuName = "AGES/Replay/Proxy Catalog", fileName = "ReplayProxyCatalog")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayCatalog.png")]
    [HelpURL(ReplayDocs.Url)]
    [Ages.EditorKit.AgesDefaultAsset("Replay")]
    public sealed class ReplayProxyCatalog : ScriptableObject
    {
        [Tooltip("Entries that map a recorded class key to the proxy prefab shown during playback.")]
        public List<ReplayProxyEntry> entries = new List<ReplayProxyEntry>();

        [Tooltip("Used for classes without an entry. Empty: a capsule.")]
        public GameObject fallback;

        [Tooltip("Where Generate Proxies writes prefab variants.")]
        public string generatedFolder = "Assets/AGES/Replay/Proxies";

        readonly Dictionary<ulong, GameObject> _runtimeByKey = new Dictionary<ulong, GameObject>();
        readonly Dictionary<string, GameObject> _runtimeByName = new Dictionary<string, GameObject>();

        /// <summary>For prefabs made at runtime, whose class keys the generator cannot know.</summary>
        public void RegisterRuntime(ulong classKey, GameObject proxy) => _runtimeByKey[classKey] = proxy;

        public void RegisterRuntime(string className, GameObject proxy) => _runtimeByName[className] = proxy;

        public void ClearRuntime()
        {
            _runtimeByKey.Clear();
            _runtimeByName.Clear();
        }

        /// <summary>The proxy prefab for a class, or null (the player then uses the fallback).</summary>
        public GameObject Find(ulong classKey, string className)
        {
            if (_runtimeByKey.TryGetValue(classKey, out var p) && p != null) return p;
            foreach (var e in entries)
                if (e.classKey == classKey && e.proxy != null) return e.proxy;
            if (!string.IsNullOrEmpty(className))
            {
                if (_runtimeByName.TryGetValue(className, out p) && p != null) return p;
                foreach (var e in entries)
                    if (e.proxy != null && e.className == className) return e.proxy;
            }
            return null;
        }
    }
}

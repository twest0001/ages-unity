// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Replay.Ngo;
using Unity.Netcode;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor.Ngo
{
    sealed class NgoSourceChoice : IReplaySourceChoice
    {
        public string Label => "Add NGO source";
        public Type Component => typeof(NgoReplaySource);
    }

    /// <summary>Prefabs of the project's NetworkPrefabsList assets.</summary>
    sealed class NgoProxyProvider : IReplayProxyProvider
    {
        static IEnumerable<GameObject> NetworkPrefabs() =>
            AssetDatabase.FindAssets("t:" + nameof(NetworkPrefabsList))
                .Select(g => AssetDatabase.LoadAssetAtPath<NetworkPrefabsList>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(l => l != null)
                .SelectMany(l => l.PrefabList)
                .Select(p => p.Prefab)
                .Where(p => p != null)
                .Distinct();

        public IEnumerable<ReplayProxySource> Sources()
        {
            foreach (var prefab in NetworkPrefabs())
            {
                if (!prefab.TryGetComponent<NetworkObject>(out var o)) continue;
                yield return new ReplayProxySource
                {
                    Prefab = prefab,
                    ClassKey = o.PrefabIdHash,
                    ClassName = prefab.name,
                    Layout = NgoVariableCache.BuildLayout(prefab, 1024),
                };
            }
        }

        public void Prepare(GameObject instance, GameObject source)
        {
            // The mirror needs the behaviour types before the behaviours go.
            var behaviours = NgoVariableCache.RecordedBehaviours(instance);
            if (behaviours.Count > 0) instance.AddComponent<NgoNetworkVariableMirror>().Configure(behaviours);
            ReplayProxyGenerator.Remove(instance, c => c is NetworkBehaviour);
            ReplayProxyGenerator.Remove(instance, c => c is NetworkObject);
        }
    }

    [CustomEditor(typeof(NgoReplaySource))]
    public sealed class NgoReplaySourceInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var source = (NgoReplaySource)target;
            if (source.networkManager == null && Object.FindAnyObjectByType<NetworkManager>() == null)
                yield return AgesIssue.Warning("No NetworkManager in the open scenes; the source records nothing without one. Add a Network Manager object.", source);
        }
    }

    [CustomEditor(typeof(NgoNetworkVariableMirror))]
    public sealed class NgoNetworkVariableMirrorInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var mirror = (NgoNetworkVariableMirror)target;
            body.Add(new Label("Holds the recorded NetworkVariables of:"));
            foreach (var name in mirror.behaviourTypes)
                body.Add(new Label("• " + (Type.GetType(name)?.Name ?? name + " (missing)")) { tooltip = name });
            if (!Application.isPlaying) return;
            var stats = new StatsPanel();
            body.Add(stats);
            body.schedule.Execute(() =>
            {
                if (mirror == null) return;
                foreach (var (name, variable) in mirror.Variables)
                    stats.Set(name, variable.GetType().GetProperty("Value")?.GetValue(variable)?.ToString() ?? variable.GetType().Name);
            }).Every(250);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var mirror = (NgoNetworkVariableMirror)target;
            foreach (var name in mirror.behaviourTypes)
                if (Type.GetType(name) == null)
                    yield return AgesIssue.Error($"{name} no longer exists: regenerate this proxy from the catalog (Generate proxies on the catalog).", mirror);
        }
    }
}

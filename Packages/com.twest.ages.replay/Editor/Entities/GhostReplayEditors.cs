// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Replay.Entities;
using Unity.Entities;
using Unity.Netcode;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor.Entities
{
    sealed class GhostSourceChoice : IReplaySourceChoice
    {
        public string Label => "Add ghost source";
        public Type Component => typeof(GhostReplaySource);
    }

    /// <summary>Prefabs with ghost authoring. Their ghost type is the prefab's asset GUID.</summary>
    sealed class GhostProxyProvider : IReplayProxyProvider
    {
        public static IEnumerable<GameObject> GhostPrefabs() =>
            ReplayProxyGenerator.AllPrefabs().Where(p => p.TryGetComponent<GhostAuthoringComponent>(out _));

        public static ulong ClassKey(GameObject prefab) =>
            GhostReplayConfig.Fold(new Unity.Entities.Hash128(AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(prefab))));

        static IEnumerable<GhostReplayConfig> Configs() =>
            AssetDatabase.FindAssets("t:" + nameof(GhostReplayConfig))
                .Select(g => AssetDatabase.LoadAssetAtPath<GhostReplayConfig>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(c => c != null);

        public IEnumerable<ReplayProxySource> Sources()
        {
            var configs = Configs().ToList();
            foreach (var prefab in GhostPrefabs())
            {
                ulong key = ClassKey(prefab);
                var layout = new ReplayChannelLayout();
                layout.Add(ReplayChannel.Transform("transform"));
                var entry = configs.Select(c => c.Find(key)).FirstOrDefault(e => e != null);
                if (entry != null)
                    foreach (var name in entry.components)
                    {
                        var type = Type.GetType(name);
                        if (GhostReplayConfig.Reject(type) == null)
                            layout.Add(ReplayChannel.Bytes(GhostReplayConfig.ChannelName(type),
                                                           TypeManager.GetTypeInfo(TypeManager.GetTypeIndex(type)).TypeSize));
                    }
                yield return new ReplayProxySource { Prefab = prefab, ClassKey = key, ClassName = prefab.name, Layout = layout };
            }
        }

        public void Prepare(GameObject instance, GameObject source)
        {
            ReplayProxyGenerator.Remove(instance, c => c is GhostAuthoringComponent);
            // Other netcode authoring components configure ghosts and mean nothing on a stand-in.
            ReplayProxyGenerator.Remove(instance, c => c.GetType().Namespace != null &&
                                                       c.GetType().Namespace.StartsWith("Unity.Netcode", StringComparison.Ordinal));
            if (!instance.TryGetComponent<GhostComponentReceiver>(out _)) instance.AddComponent<GhostComponentReceiver>();
        }
    }

    [CustomEditor(typeof(GhostReplayConfig))]
    public sealed class GhostReplayConfigInspector : AgesInspector
    {
        VisualElement _list;

        GhostReplayConfig Config => (GhostReplayConfig)target;

        protected override void BuildBody(VisualElement body)
        {
            _list = new VisualElement();
            body.Add(_list);
            Button add = null;
            add = new Button(() =>
            {
                var entries = GhostProxyProvider.GhostPrefabs()
                    .Where(p => Config.Find(GhostProxyProvider.ClassKey(p)) == null)
                    .Select(p => new AgesDropdown.Entry { Path = p.name, Payload = p });
                AgesDropdown.Show(add, "Ghost type", entries, o =>
                {
                    var prefab = (GameObject)o;
                    Change("Add ghost type", () => Config.entries.Add(new GhostReplayEntry
                    {
                        name = prefab.name,
                        prefab = prefab,
                        classKey = GhostProxyProvider.ClassKey(prefab),
                    }));
                });
            }) { text = "Add ghost type ▾" };
            body.Add(add);
            Rebuild();
        }

        void Change(string action, Action change)
        {
            AgesUndo.Modify(Config, action, change);
            serializedObject.Update();
            Rebuild();
            Revalidate();
        }

        static int Size(Type type) => TypeManager.GetTypeInfo(TypeManager.GetTypeIndex(type)).TypeSize;

        static IEnumerable<Type> Recordable()
        {
            TypeManager.Initialize();
            return TypeCache.GetTypesDerivedFrom<IComponentData>()
                .Where(t => t.IsValueType && t.IsPublic && !t.ContainsGenericParameters && GhostReplayConfig.Reject(t) == null);
        }

        void Rebuild()
        {
            _list.Clear();
            foreach (var entry in Config.entries.ToList())
            {
                var card = new AgesCard(entry.name);
                int total = 48;
                foreach (var name in entry.components.ToList())
                {
                    var type = Type.GetType(name);
                    var row = new VisualElement();
                    row.AddToClassList("ages-row");
                    var label = new Label(type != null ? type.Name : name) { tooltip = name };
                    label.AddToClassList("ages-grow");
                    label.AddToClassList("ages-ellipsis");
                    row.Add(label);
                    if (type != null && GhostReplayConfig.Reject(type) == null)
                    {
                        total += Size(type);
                        row.Add(new Label(Size(type) + " B"));
                    }
                    row.Add(new Button(() => Change("Remove component", () => entry.components.Remove(name))) { text = "−" });
                    card.Add(row);
                }
                var sum = new Label($"{total} B per ghost and tick, before compression (transform included)");
                sum.AddToClassList("ages-muted");
                card.Add(sum);

                var buttons = new VisualElement();
                buttons.AddToClassList("ages-row");
                Button add = null;
                add = new Button(() => AgesDropdown.Show(add, "Component", Recordable()
                    .Where(t => !entry.components.Contains(t.AssemblyQualifiedName))
                    .OrderBy(t => t.FullName)
                    .Select(t => new AgesDropdown.Entry
                    {
                        Path = $"{(t.Namespace ?? "Global").Replace('.', '/')}/{t.Name} ({Size(t)} B)",
                        Payload = t,
                    }), o => Change("Record component", () => entry.components.Add(((Type)o).AssemblyQualifiedName))))
                { text = "Record component ▾" };
                buttons.Add(add);
                buttons.Add(new Button(() => Change("Remove ghost type", () => Config.entries.Remove(entry))) { text = "Remove ghost type" });
                card.Add(buttons);
                _list.Add(card);
            }
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var config = (GhostReplayConfig)target;
            foreach (var entry in config.entries)
            {
                if (entry.prefab != null && entry.classKey != GhostProxyProvider.ClassKey(entry.prefab))
                    yield return AgesIssue.Error($"{entry.name}: the class key does not match its prefab.", config)
                        .WithFix("Update key", () => Change("Update class key", () => entry.classKey = GhostProxyProvider.ClassKey(entry.prefab)));
                foreach (var name in entry.components)
                {
                    var reason = GhostReplayConfig.Reject(Type.GetType(name));
                    if (reason != null)
                        yield return AgesIssue.Error($"{entry.name}: {name.Split(',')[0]} cannot be recorded: {reason}.", config)
                            .WithFix("Remove", () => Change("Remove component", () => entry.components.Remove(name)));
                }
            }
        }
    }

    [CustomEditor(typeof(GhostReplaySource))]
    public sealed class GhostReplaySourceInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var source = (GhostReplaySource)target;
            if (source.config == null)
                yield return AgesIssue.Info("No ghost replay config: only ghost transforms are recorded.", source);
        }
    }

    [CustomEditor(typeof(GhostComponentReceiver))]
    public sealed class GhostComponentReceiverInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new HelpBox("Hands recorded ghost components to scripts on this object that implement IReplayComponentReceiver<T>.",
                                 HelpBoxMessageType.Info));
        }
    }
}

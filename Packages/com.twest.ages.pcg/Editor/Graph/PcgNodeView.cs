// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// The strip under every node: time and element count from the watched generator, or,
    /// for spawners, what they spawn. Spawners also accept dragged meshes and prefabs.
    /// </summary>
    internal sealed class PcgNodeView : NodeView<PcgNode>
    {
        VisualElement _strip;
        Label _text;
        string _class;

        public override void OnViewBuilt()
        {
            _strip = new VisualElement();
            _strip.AddToClassList("ages-pcg-status");
            var sheet = AgesStyles.LoadUss("com.twest.ages.pcg", "Editor/UI/PcgEditor.uss");
            if (sheet != null) _strip.styleSheets.Add(sheet);
            var dot = new VisualElement();
            dot.AddToClassList("ages-pcg-status__dot");
            _strip.Add(dot);
            _text = new Label();
            _text.AddToClassList("ages-pcg-status__text");
            _strip.Add(_text);
            View.Root.Add(_strip);
            _strip.schedule.Execute(Tick).Every(300);
            if (Node is MeshSpawnerNode || Node is PrefabSpawnerNode) SpawnerDrop.Register(View.Root, Node);
            Tick();
        }

        public override void OnCullingChanged(bool cullingEnabled)
        {
            if (!cullingEnabled && _strip != null && _strip.parent == null) View.Root.Add(_strip);
        }

        void Show(string text, string state, string tooltip)
        {
            _strip.style.display = text == null ? DisplayStyle.None : DisplayStyle.Flex;
            if (text == null) return;
            if (_text.text != text) _text.text = text;
            _strip.tooltip = tooltip;
            if (_class == state) return;
            if (_class != null) _strip.RemoveFromClassList("ages-pcg-status--" + _class);
            _strip.AddToClassList("ages-pcg-status--" + state);
            _class = state;
        }

        void Tick()
        {
            if (Node == null || Node.Graph == null) return;
            string summary = Summary();
            if (Node.Get<bool>(PcgNode.DisabledOption))
            {
                Show(Join("disabled", summary), "off", "Passes its first input through.");
                return;
            }
            var asset = GraphDebug.AssetOf(Node.Graph);
            if (!GraphDebug.Enabled || asset == null || !GraphDebug.TryGet(asset, Node.ID, out var status))
            {
                Show(summary, "off", null);
                return;
            }
            bool busy = status.state != AgesPcgH.AGES_PCG_GEN_STATE_IDLE;
            bool ran = status.executions + status.cacheHits > 0;
            string numbers = status.failed ? "error, see the Console"
                : !ran ? status.culled > 0 ? "culled" : "did not run"
                : status.executions == 0 ? $"cached · {status.elements:N0} out"
                : $"{Inspection.Number(status.milliseconds)} ms · {status.elements:N0} out";
            Show(Join(numbers, summary), status.failed ? "error" : busy ? "busy" : ran ? "ok" : "off",
                 $"{status.executions} runs, {status.cacheHits} from cache, {status.culled} culled");
            Preview(ran ? status.elements.ToString("N0") : null);
        }

        void Preview(string text)
        {
            var context = GraphDebug.ContextOf(Node.Graph);
            if (context == null) return;
            foreach (var port in Node.GetOutputPorts())
            {
                var reference = context.GetPortReference(port.ID);
                if (text == null || !port.IsConnected) reference.ClearPreview();
                else reference.SetPreview(text);
            }
        }

        static string Join(string a, string b) => string.IsNullOrEmpty(b) ? a : a + "\n" + b;

        string Summary()
        {
            IEnumerable<(Object asset, int weight)> entries = Node switch
            {
                MeshSpawnerNode mesh => mesh.Choices.entries.Select(e => ((Object)e?.mesh, e?.weight ?? 0)),
                PrefabSpawnerNode prefab => prefab.Choices.entries.Select(e => ((Object)e?.prefab, e?.weight ?? 0)),
                _ => null,
            };
            if (entries == null) return null;
            var list = entries.ToList();
            if (list.Count == 0) return "Drop meshes or prefabs here";
            var text = string.Join(", ", list.Take(3).Select(e => $"{(e.asset != null ? e.asset.name : "(none)")} ×{e.weight}"));
            return list.Count > 3 ? $"{text}, +{list.Count - 3}" : text;
        }
    }

    /// <summary>Drag meshes (or objects with a MeshFilter) and prefabs onto a spawner node.</summary>
    internal static class SpawnerDrop
    {
        public static void Register(VisualElement target, PcgNode node)
        {
            target.RegisterCallback<DragUpdatedEvent>(e =>
            {
                if (!Accepts(node, DragAndDrop.objectReferences)) return;
                DragAndDrop.visualMode = DragAndDropVisualMode.Copy;
                e.StopPropagation();
            });
            target.RegisterCallback<DragPerformEvent>(e =>
            {
                if (!Accepts(node, DragAndDrop.objectReferences)) return;
                DragAndDrop.AcceptDrag();
                Add(node, DragAndDrop.objectReferences);
                e.StopPropagation();
            });
        }

        static bool Accepts(PcgNode node, Object[] objects) =>
            objects.Any(o => node is MeshSpawnerNode ? o is Mesh || MeshOf(o) != null : o is GameObject);

        static Mesh MeshOf(Object o) =>
            o is GameObject go && go.GetComponentInChildren<MeshFilter>() is { } filter ? filter.sharedMesh : null;

        /// <summary>Appends one entry per usable object; returns how many were added.</summary>
        public static int Add(PcgNode node, IEnumerable<Object> objects)
        {
            var option = node.GetNodeOptionByName(SpawnerWrite.EntriesOption);
            if (option == null) return 0;
            int added = 0;
            node.Graph.UndoBeginRecordGraph("Add spawner entries", new Node[] { node });
            if (node is MeshSpawnerNode mesh)
            {
                var choices = new MeshChoices { entries = mesh.Choices.entries.ToList() };
                foreach (var o in objects)
                {
                    var m = o as Mesh ?? MeshOf(o);
                    if (m == null) continue;
                    var renderer = o is GameObject go ? go.GetComponentInChildren<MeshRenderer>() : null;
                    choices.entries.Add(new MeshChoice
                    {
                        mesh = m,
                        materials = renderer != null ? renderer.sharedMaterials : System.Array.Empty<Material>(),
                    });
                    added++;
                }
                option.TrySetValue(choices);
            }
            else if (node is PrefabSpawnerNode prefab)
            {
                var choices = new PrefabChoices { entries = prefab.Choices.entries.ToList() };
                foreach (var go in objects.OfType<GameObject>())
                {
                    choices.entries.Add(new PrefabChoice { prefab = go });
                    added++;
                }
                option.TrySetValue(choices);
            }
            node.Graph.UndoEndRecordGraph();
            return added;
        }
    }
}

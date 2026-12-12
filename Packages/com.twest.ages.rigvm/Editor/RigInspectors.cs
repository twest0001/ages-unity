// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Rigvm.EditorTools
{
    [CustomEditor(typeof(RigHierarchyAsset))]
    sealed class RigHierarchyInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var asset = (RigHierarchyAsset)target;
            body.Add(new Button(() => RigImport.FromSelection(asset)) { text = "Import From Selected Skeleton" });
            body.Add(new Button(() => RigHierarchyWindow.Open(asset)) { text = "Open Rig Hierarchy" });
            body.Add(new Button(() => RigImport.Cook(asset)) { text = "Cook" });
            AddFields(body);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (RigHierarchyAsset)target;
            var seen = new HashSet<(RigElementKind, string)>();
            for (int i = 0; i < asset.elements.Count; i++)
            {
                var e = asset.elements[i];
                if (string.IsNullOrEmpty(e.name)) yield return AgesIssue.Error($"Element {i} has no name: type a name for it in the hierarchy.", asset);
                else if (!seen.Add((e.kind, e.name))) yield return AgesIssue.Error($"Two {e.kind} elements are named {e.name}: rename one of them.", asset);
                if (e.parent < -1 || e.parent >= i)
                {
                    int at = i;
                    yield return AgesIssue.Error($"{e.name}: the parent must be an earlier element.", asset)
                        .WithFix("Make it a root element", () => AgesUndo.Modify(asset, "Fix element parent", () =>
                        {
                            var fixedElement = asset.elements[at];
                            fixedElement.parent = -1;
                            asset.elements[at] = fixedElement;
                        }));
                }
                else if (e.kind == RigElementKind.Bone && e.parent >= 0 && asset.elements[e.parent].kind != RigElementKind.Bone)
                    yield return AgesIssue.Error($"{e.name}: a bone's parent must be a bone: choose a bone as its parent.", asset);
            }
            if (asset.elements.Count == 0)
                yield return AgesIssue.Info("The hierarchy is empty. Add a root bone, or import one from a skeleton.", asset);
            else if (asset.Cooked == null || asset.Cooked.Length == 0)
                yield return AgesIssue.Warning("Not cooked.", asset).WithFix("Cook", () => RigImport.Cook(asset));
        }
    }

    [CustomEditor(typeof(RigGraphAsset))]
    sealed class RigGraphAssetInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (RigGraphAsset)target;
            if (asset.hierarchy == null) yield return AgesIssue.Error("Assign a rig hierarchy.", asset).WithAssignOrCreateAsset<RigHierarchyAsset>(asset, "hierarchy");
            if (asset.Program == null || asset.Program.Length == 0)
                yield return AgesIssue.Warning("No compiled program: build the graph with the Rig Graph Builder, then reimport this asset.", asset);
        }
    }

    [CustomEditor(typeof(RigGraph))]
    sealed class RigGraphInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var rig = (RigGraph)target;
            if (rig.graph == null) { yield return AgesIssue.Error("Assign a rig program.", rig).WithAssignOrCreateAsset<RigGraphAsset>(rig, "graph"); yield break; }
            if (rig.graph.hierarchy == null) yield break;
            var names = new HashSet<string>(rig.GetComponentsInChildren<Transform>(true).Select(t => t.name));
            foreach (var e in rig.graph.hierarchy.elements)
                if (e.kind == RigElementKind.Bone && !names.Contains(e.name))
                    yield return AgesIssue.Error($"No child transform named {e.name}: rename a child of this object to match, or remove the bone from the hierarchy.", rig);
        }
    }

    static class RigImport
    {
        /// <summary>
        /// Takes the skin bones below the selected object, plus the transforms between
        /// them and it, so every bone's parent is its Unity parent.
        /// </summary>
        public static void FromSelection(RigHierarchyAsset asset)
        {
            var root = Selection.gameObjects.FirstOrDefault(g => !EditorUtility.IsPersistent(g)) ?? Selection.activeGameObject;
            if (root == null)
            {
                Debug.LogError("Select a character in the Hierarchy first (lock the Inspector to keep this asset open).", asset);
                return;
            }
            var wanted = new HashSet<Transform>();
            foreach (var skin in root.GetComponentsInChildren<SkinnedMeshRenderer>(true))
                foreach (var bone in skin.bones)
                    for (var t = bone; t != null && t != root.transform; t = t.parent)
                        wanted.Add(t);
            var all = root.GetComponentsInChildren<Transform>(true); // parents come before children
            if (wanted.Count == 0) wanted.UnionWith(all.Skip(1));

            Undo.RecordObject(asset, "Import skeleton");
            var kept = asset.elements.Where(e => e.kind != RigElementKind.Bone).ToList();
            var index = new Dictionary<Transform, int>();
            asset.elements.Clear();
            foreach (var t in all)
            {
                if (!wanted.Contains(t)) continue;
                index[t] = asset.elements.Count;
                asset.elements.Add(new RigElement
                {
                    name = t.name,
                    kind = RigElementKind.Bone,
                    parent = t.parent != null && index.TryGetValue(t.parent, out var p) ? p : -1,
                    position = t.localPosition,
                    rotation = t.localRotation,
                    scale = t.localScale,
                });
            }
            // Nulls, controls and curves survive a re-import; their old parents may not.
            foreach (var e in kept)
            {
                var copy = e;
                copy.parent = -1;
                asset.elements.Add(copy);
            }
            EditorUtility.SetDirty(asset);
            Cook(asset);
        }

        public static void Cook(RigHierarchyAsset asset)
        {
            Undo.RecordObject(asset, "Cook rig hierarchy");
            try
            {
                asset.Cook();
                EditorUtility.SetDirty(asset);
            }
            catch (System.Exception e)
            {
                Debug.LogException(e, asset);
            }
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Flesh.Editor
{
    /// <summary>Makes a flesh asset and body from a skinned mesh renderer.</summary>
    sealed class FleshBuilderWindow : AgesWindow
    {
        protected override string SystemName => FleshSystem.Name;
        protected override string SystemPackage => FleshSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.flesh/Documentation~/index.md";

        [SerializeField] SkinnedMeshRenderer skin;
        [SerializeField] float cellSize = 0.05f;
        [SerializeField] float coreRadius = 0.05f;
        [SerializeField] FleshAsset tetMesh;
        [SerializeField] FleshAsset muscleAsset;
        [SerializeField] Transform muscleOrigin, muscleInsertion;
        [SerializeField] float muscleRadius = 0.05f;

        [MenuItem("Window/AGES/Flesh/Flesh Builder")]
        [AgesTool("com.twest.ages.flesh", "Flesh Builder", Description = "Make a soft body from a skinned mesh")]
        static FleshBuilderWindow Open()
        {
            var w = GetWindow<FleshBuilderWindow>();
            w.titleContent = new GUIContent("Flesh Builder");
            return w;
        }

        protected override void BuildContent(VisualElement content)
        {
            if (!skin && Selection.activeGameObject) skin = Selection.activeGameObject.GetComponentInChildren<SkinnedMeshRenderer>();
            var source = new ObjectField("Skinned mesh")
            {
                objectType = typeof(SkinnedMeshRenderer), allowSceneObjects = true, value = skin,
                tooltip = "A closed, skinned surface",
            };
            source.RegisterValueChangedCallback(e => skin = (SkinnedMeshRenderer)e.newValue);
            content.Add(source);
            var cell = new FloatField("Cell size (m)") { value = cellSize, tooltip = "Edge of the lattice cells the tets are cut from" };
            cell.RegisterValueChangedCallback(e => cellSize = Mathf.Max(0.001f, e.newValue));
            content.Add(cell);
            var core = new FloatField("Bone core radius (m)") { value = coreRadius, tooltip = "Vertices this close to a bone follow it exactly" };
            core.RegisterValueChangedCallback(e => coreRadius = Mathf.Max(0f, e.newValue));
            content.Add(core);
            var imported = new ObjectField("Imported tet mesh")
            {
                objectType = typeof(FleshAsset), value = tetMesh,
                tooltip = "Optional: use the tetrahedra of an imported .node or .msh file instead of meshing the surface",
            };
            imported.RegisterValueChangedCallback(e => tetMesh = (FleshAsset)e.newValue);
            content.Add(imported);
            content.Add(new Button(Create) { text = "Create flesh asset and body" });

            var heading = new Label("Add a muscle");
            heading.AddToClassList("ages-muted");
            content.Add(heading);
            var asset = new ObjectField("Flesh asset") { objectType = typeof(FleshAsset), value = muscleAsset };
            asset.RegisterValueChangedCallback(e => muscleAsset = (FleshAsset)e.newValue);
            content.Add(asset);
            var origin = new ObjectField("Origin") { objectType = typeof(Transform), allowSceneObjects = true, value = muscleOrigin };
            origin.RegisterValueChangedCallback(e => muscleOrigin = (Transform)e.newValue);
            content.Add(origin);
            var insertion = new ObjectField("Insertion") { objectType = typeof(Transform), allowSceneObjects = true, value = muscleInsertion };
            insertion.RegisterValueChangedCallback(e => muscleInsertion = (Transform)e.newValue);
            content.Add(insertion);
            var radius = new FloatField("Radius (m)") { value = muscleRadius };
            radius.RegisterValueChangedCallback(e => muscleRadius = Mathf.Max(0.001f, e.newValue));
            content.Add(radius);
            content.Add(new Button(AddMuscle)
            {
                text = "Add muscle and cook",
                tooltip = "Origin and insertion are two transforms placed in the bind pose of the skinned mesh above",
            });
        }

        void AddMuscle()
        {
            if (!skin || !muscleAsset || !muscleOrigin || !muscleInsertion)
            {
                Issues.Set(new[] { AgesIssue.Error("Pick the skinned mesh, the flesh asset, an origin and an insertion.") });
                return;
            }
            try
            {
                var toBind = skin.transform.worldToLocalMatrix;
                AgesUndo.Record(muscleAsset, "Add flesh muscle");
                FleshBuilder.AddMuscle(muscleAsset, muscleOrigin.name, toBind.MultiplyPoint3x4(muscleOrigin.position),
                    toBind.MultiplyPoint3x4(muscleInsertion.position), muscleRadius);
                muscleAsset.Cook();
                AgesUndo.Changed(muscleAsset);
                Issues.Set(FleshAssetEditing.Issues(muscleAsset));
            }
            catch (Exception e)
            {
                Issues.Set(new[] { AgesIssue.Error(e.Message, muscleAsset) });
            }
        }

        void Create()
        {
            if (!skin)
            {
                Issues.Set(new[] { AgesIssue.Error("Pick a skinned mesh renderer.") });
                return;
            }
            string path = EditorUtility.SaveFilePanelInProject("Save flesh asset", skin.name + " Flesh", "asset", "Where to save the asset");
            if (string.IsNullOrEmpty(path)) return;
            try
            {
                var asset = CreateInstance<FleshAsset>();
                FleshBuilder.Build(asset, skin, cellSize, coreRadius, tetMesh);
                asset.Cook();
                AssetDatabase.CreateAsset(asset, path);
                AgesUndo.Created(asset, "Create flesh asset");
                var body = skin.GetComponent<FleshBody>();
                if (!body) body = Undo.AddComponent<FleshBody>(skin.gameObject);
                AgesUndo.Modify(body, "Assign flesh asset", () => body.asset = asset);
                Issues.Set(FleshAssetEditing.Issues(asset));
                Selection.activeObject = asset;
            }
            catch (Exception e)
            {
                Issues.Set(new[] { AgesIssue.Error(e.Message, skin) });
            }
        }
    }

    static class FleshMenus
    {
        [MenuItem("GameObject/AGES/Flesh Body", false, 10)]
        static void AddBody(MenuCommand command)
        {
            var go = command.context as GameObject ?? Selection.activeGameObject;
            var skin = go ? go.GetComponentInChildren<SkinnedMeshRenderer>() : null;
            if (!skin) { Debug.LogWarning("[ages] flesh: select a GameObject with a Skinned Mesh Renderer."); return; }
            if (!skin.GetComponent<FleshBody>()) Undo.AddComponent<FleshBody>(skin.gameObject);
        }

        [MenuItem("GameObject/AGES/Flesh Collider", false, 11)]
        static void AddCollider(MenuCommand command)
        {
            var go = new GameObject("Flesh Collider");
            go.AddComponent<FleshCollider>();
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create flesh collider");
            Selection.activeObject = go;
        }

        [MenuItem("Window/AGES/Flesh/Create Sample")]
        static void CreateSample()
        {
            var skin = FleshSampleRig.Create();
            var asset = ScriptableObject.CreateInstance<FleshAsset>();
            asset.name = "Flesh Sample Asset";
            try
            {
                FleshBuilder.Build(asset, skin, 0.06f, 0.05f);
                asset.Cook();
                skin.gameObject.AddComponent<FleshBody>().asset = asset;
            }
            catch (System.Exception e) { Debug.LogWarning("[ages] flesh sample: " + e.Message); }
            skin.sharedMaterial = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline
                ? UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline.defaultMaterial
                : AssetDatabase.GetBuiltinExtraResource<Material>("Default-Material.mat");
            Undo.RegisterCreatedObjectUndo(skin.gameObject, "Create flesh sample");
            Selection.activeObject = skin.gameObject;
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>
    /// One window for setting up a humanoid character: import as Humanoid, colliders, ragdoll with human joint limits,
    /// wind, and outfit. Pick a model or a character in the scene and press Set up everything; each step also has its
    /// own button. In Play mode it has buttons to try a fall, a stumble, a get-up and a gust.
    /// </summary>
    [AgesCapture(520, 760)]
    public sealed class CharacterSetupWindow : AgesWindow
    {
        [SerializeField] GameObject target;
        [SerializeField] HumanoidSetupOptions options = new HumanoidSetupOptions();
        VisualElement _importBox, _stepsBox, _tryBox, _outfitBox;
        ObjectField _targetField;
        Label _targetInfo;
        readonly List<VisualElement> _stepRows = new List<VisualElement>();

        protected override string SystemPackage => CharacterEditorUtil.Package;
        protected override string DocsUrl => CharacterEditorUtil.Docs;
        protected override int RefreshMs => 500;

        [MenuItem("Window/AGES/Character Setup/Character Setup")]
        [AgesTool(CharacterEditorUtil.Package, "Character Setup", Description = "One-click humanoid setup: import, ragdoll, wind and outfit", Order = 0)]
        public static CharacterSetupWindow Open() => GetWindow<CharacterSetupWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Character Setup");
            Selection.selectionChanged += OnSelection;
        }

        void OnDisable() => Selection.selectionChanged -= OnSelection;

        void OnSelection()
        {
            var go = Selection.activeGameObject;
            if (go == null || go == target) return;
            if (go.GetComponentInChildren<Animator>(true) == null && go.GetComponentInChildren<SkinnedMeshRenderer>(true) == null) return;
            target = go;
            if (_targetField != null) _targetField.SetValueWithoutNotify(go);
            Refresh();
        }

        /// <summary>Sets the character the window works on (tests and menu commands).</summary>
        public void SetTarget(GameObject go)
        {
            target = go;
            _targetField?.SetValueWithoutNotify(go);
            Refresh();
        }

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            var pick = new VisualElement();
            pick.AddToClassList("ages-row");
            _targetField = new ObjectField("Character") { objectType = typeof(GameObject), allowSceneObjects = true, value = target };
            _targetField.AddToClassList("ages-grow");
            _targetField.RegisterValueChangedCallback(e => { target = e.newValue as GameObject; Refresh(); });
            pick.Add(_targetField);
            pick.Add(new Button(() =>
            {
                var go = Selection.activeGameObject;
                if (go != null) SetTarget(go);
            }) { text = "Use selection", tooltip = "Take the object selected in the Hierarchy or Project window" });
            scroll.Add(pick);
            _targetInfo = new Label();
            _targetInfo.AddToClassList("ages-muted");
            scroll.Add(_targetInfo);

            _importBox = new VisualElement();
            scroll.Add(_importBox);

            _stepsBox = new AgesSection("Setup", "ages.charsetup.window.steps");
            scroll.Add(_stepsBox);

            var opts = new AgesSection("Ragdoll options", "ages.charsetup.window.options", open: false);
            var so = new SerializedObject(this);
            var optProp = so.FindProperty("options");
            foreach (string path in new[] { "ragdoll.totalMass", "ragdoll.style", "ragdoll.height", "rootCollider", "wind", "outfitSwapper" })
            {
                var f = new PropertyField(optProp.FindPropertyRelative(path));
                f.Bind(so);
                opts.Add(f);
            }
            scroll.Add(opts);

            _outfitBox = new AgesSection("Outfit", "ages.charsetup.window.outfit");
            scroll.Add(_outfitBox);
            _tryBox = new AgesSection("Try it (Play mode)", "ages.charsetup.window.try");
            scroll.Add(_tryBox);

            // The visible rows are rebuilt on refresh; the controls that hold state are made once.
            BuildOutfit();
            BuildTry();
        }

        // ---- sections --------------------------------------------------------------------------------------------

        AgesCharacterRagdoll LiveRagdoll()
        {
            if (target == null || !Application.isPlaying || EditorUtility.IsPersistent(target)) return null;
            return target.GetComponent<AgesCharacterRagdoll>();
        }

        void BuildTry()
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            Button B(string text, System.Action<AgesCharacterRagdoll> act) =>
                new Button(() => { var r = LiveRagdoll(); if (r != null) act(r); }) { text = text };
            row.Add(B("Fall", r => r.Fall(r.transform.forward * -40f + Vector3.up * 20f)));
            row.Add(B("Stumble", r => r.Stumble(-r.transform.forward * (r.stumbleImpulse * 1.5f))));
            row.Add(B("Get up", r => r.GetUp()));
            row.Add(B("Push", r => r.Push(-r.transform.forward * (r.knockdownImpulse * 0.7f), r.Hips.worldCenterOfMass)));
            _tryBox.Add(row);
            var wind = new Slider("Wind (m/s)", 0f, 40f) { showInputField = true, value = CharacterWind.Uniform.magnitude };
            wind.RegisterValueChangedCallback(e => CharacterWind.Uniform = new Vector3(0f, 0f, e.newValue));
            wind.tooltip = "A uniform wind along +Z for every character with Ragdoll Wind";
            _tryBox.Add(wind);
            _tryBox.Add(new Label("Needs Play mode and a set-up character.") { name = "try-hint" });
            _tryBox[_tryBox.childCount - 1].AddToClassList("ages-muted");
            _tryBox.SetEnabled(false);
        }

        void BuildOutfit()
        {
            var field = new ObjectField("Outfit") { objectType = typeof(CharacterOutfit), allowSceneObjects = false };
            field.RegisterValueChangedCallback(e => options.outfit = e.newValue as CharacterOutfit);
            _outfitBox.Add(field);
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(new Button(() => { var o = CharacterEditorUtil.HiVisOutfit(); options.outfit = o; field.SetValueWithoutNotify(o); }) { text = "Hi-vis crew outfit", tooltip = "Create (or find) a hi-vis vest and hard hat outfit" });
            row.Add(new Button(() => WithSwapper(s => { Undo.RegisterFullObjectHierarchyUndo(s.gameObject, "Apply outfit"); s.Apply(options.outfit); })) { text = "Put on" });
            row.Add(new Button(() => WithSwapper(s => { Undo.RegisterFullObjectHierarchyUndo(s.gameObject, "Remove outfit"); s.Revert(); })) { text = "Take off" });
            _outfitBox.Add(row);
        }

        void WithSwapper(System.Action<OutfitSwapper> act)
        {
            if (target == null || EditorUtility.IsPersistent(target)) return;
            var s = target.GetComponent<OutfitSwapper>();
            if (s == null) s = Undo.AddComponent<OutfitSwapper>(target);
            act(s);
            EditorUtility.SetDirty(s);
            Refresh();
        }

        protected override void OnRefresh()
        {
            if (_stepsBox == null) return;
            bool asset = target != null && EditorUtility.IsPersistent(target);
            bool model = CharacterEditorUtil.IsModelAsset(target);
            _targetInfo.text = target == null ? "Pick a character model from the Project window or a character in the scene."
                : asset ? (model ? "A model file. Make it humanoid, then add it to the scene to set it up." : "A prefab asset. Open it in the scene (or drag an instance in) to set it up.")
                : "A character in the scene.";

            RebuildImport(model);
            var issues = new List<AgesIssue>();
            RebuildSteps(asset, issues);
            Issues.Set(issues);
            _tryBox.SetEnabled(LiveRagdoll() != null);
        }

        void RebuildImport(bool model)
        {
            _importBox.Clear();
            if (!model) return;
            string path = AssetDatabase.GetAssetPath(target);
            bool humanoid = ModelImportSetup.IsHumanoid(path);
            var card = new AgesSection("Model import", "ages.charsetup.window.import");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var chip = new StatusChip(humanoid ? AgesStatus.Ok : AgesStatus.Warn, humanoid ? "Humanoid" : ModelImportSetup.RigOf(path));
            row.Add(chip);
            var label = new Label(humanoid ? "Animations from any humanoid retarget to this model." : "Not a humanoid yet: animations from other humanoids will not retarget.");
            label.AddToClassList("ages-grow");
            label.AddToClassList("ages-muted");
            row.Add(label);
            if (!humanoid)
                row.Add(new Button(() =>
                {
                    string problem = ModelImportSetup.MakeHumanoid(path);
                    if (problem.Length > 0) ShowNotification(new GUIContent(problem));
                    Refresh();
                }) { text = "Make humanoid" });
            card.Add(row);
            row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() =>
            {
                var instance = (GameObject)PrefabUtility.InstantiatePrefab(target);
                CharacterEditorUtil.Place(instance, "Add character");
                SetTarget(instance);
            }) { text = "Add to scene", tooltip = "Place an instance in the open scene and set it up there" });
            card.Add(row);
            _importBox.Add(card);
        }

        void RebuildSteps(bool asset, List<AgesIssue> issues)
        {
            // keep the section's header; rows below are rebuilt
            var section = (AgesSection)_stepsBox;
            foreach (var c in _stepRows) c.RemoveFromHierarchy();
            _stepRows.Clear();
            if (target == null || asset)
            {
                var empty = new Label(asset ? "Set-up steps appear once the character is in the scene." : "No character picked.");
                empty.AddToClassList("charsetup-row");
                empty.AddToClassList("ages-empty");
                section.Add(empty);
                _stepRows.Add(empty);
                return;
            }
            var steps = HumanoidSetup.Steps(target, options);
            int open = 0;
            foreach (var step in steps)
            {
                bool done = step.IsDone();
                if (!done) open++;
                var row = new VisualElement();
                row.AddToClassList("charsetup-row");
                row.AddToClassList("ages-row");
                row.Add(new StatusChip(done ? AgesStatus.Ok : step.Apply == null ? AgesStatus.Error : AgesStatus.Warn, done ? "Done" : step.Apply == null ? "Needs you" : "Open"));
                var text = new Label($"{step.Name}") { tooltip = step.Detail };
                text.AddToClassList("ages-grow");
                row.Add(text);
                if (!done && step.Apply != null)
                {
                    var s = step;
                    row.Add(new Button(() => RunStep(s)) { text = "Fix" });
                }
                section.Add(row);
                _stepRows.Add(row);
                if (!done && step.Apply == null)
                    issues.Add(AgesIssue.Error($"{step.Name}: {step.Problem}", target));
            }
            var all = new Button(RunAll) { text = open == 0 ? "Set up again (nothing to do)" : "Set up everything" };
            all.AddToClassList("ages-primary");
            all.AddToClassList("charsetup-row");
            all.SetEnabled(open > 0);
            section.Add(all);
            _stepRows.Add(all);
        }

        void RunStep(SetupStep step)
        {
            Undo.RegisterFullObjectHierarchyUndo(target, "Set up character: " + step.Name);
            step.Apply();
            EditorUtility.SetDirty(target);
            Refresh();
        }

        void RunAll()
        {
            var (done, problems) = CharacterEditorUtil.SetUp(target, options);
            if (problems.Count > 0) ShowNotification(new GUIContent(problems[0]));
            else if (done.Count > 0) ShowNotification(new GUIContent("Set up: " + string.Join(", ", done)));
            Refresh();
        }
    }
}

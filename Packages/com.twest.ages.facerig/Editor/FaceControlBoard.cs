// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.UIElements;

namespace Ages.Facerig.EditorTools
{
    /// <summary>Sliders for a face's GUI and raw controls, with Scene preview in Edit mode.</summary>
    public sealed class FaceControlBoard : AgesWindow
    {
        [Serializable]
        sealed class Pose
        {
            public bool gui;
            public List<string> names = new List<string>();
            public List<float> values = new List<float>();
        }

        [SerializeField] AgesFaceRig face;
        [SerializeField] AnimationClip clip;
        [SerializeField] float keyTime;
        ScrollView _list;
        string _filter = "";
        bool _preview;

        protected override string SystemName => AgesFacerigH.AGES_FACERIG_SYSTEM_NAME;
        protected override string SystemPackage => "com.twest.ages.facerig";
        protected override string DocsUrl => "Packages/com.twest.ages.facerig/Documentation~/index.md";

        [MenuItem("Window/AGES/Face Rig/Control Board")]
        [AgesTool("com.twest.ages.facerig", "Face Control Board", Description = "Pose a face rig with sliders.", Order = 10)]
        static void OpenMenu() => Open(Selection.activeGameObject != null ? Selection.activeGameObject.GetComponent<AgesFaceRig>() : null);

        public static void Open(AgesFaceRig target)
        {
            var window = GetWindow<FaceControlBoard>();
            if (target != null) window.SetFace(target);
            window.Show();
        }

        void OnEnable()
        {
            titleContent = new GUIContent("Face Control Board");
            Undo.undoRedoPerformed += Changed;
            EditorSceneManager.sceneSaving += BeforeSave;
            EditorSceneManager.sceneSaved += AfterSave;
            EditorApplication.playModeStateChanged += PlayModeChanged;
        }

        void OnDisable()
        {
            Undo.undoRedoPerformed -= Changed;
            EditorSceneManager.sceneSaving -= BeforeSave;
            EditorSceneManager.sceneSaved -= AfterSave;
            EditorApplication.playModeStateChanged -= PlayModeChanged;
            EndPreview();
        }

        // A preview must never be saved into the scene or carried into Play mode.
        void BeforeSave(Scene scene, string path)
        {
            if (_preview && face != null) face.RestoreBindPose();
        }

        void AfterSave(Scene scene) => Preview();

        void PlayModeChanged(PlayModeStateChange change)
        {
            if (change == PlayModeStateChange.ExitingEditMode) EndPreview();
        }

        protected override void BuildContent(VisualElement content)
        {
            var pick = new ObjectField("Face") { objectType = typeof(AgesFaceRig), allowSceneObjects = true, value = face };
            pick.RegisterValueChangedCallback(e => SetFace(e.newValue as AgesFaceRig));
            content.Add(pick);

            var row = new VisualElement();
            row.style.flexDirection = FlexDirection.Row;
            row.style.flexWrap = Wrap.Wrap;
            var preview = new Toggle("Preview") { value = _preview };
            preview.RegisterValueChangedCallback(e =>
            {
                _preview = e.newValue;
                if (_preview) Preview();
                else if (face != null) face.RestoreBindPose();
            });
            row.Add(preview);
            row.Add(new Button(() => SetKind(AgesFaceRig.ControlKind.Gui)) { text = "GUI controls" });
            row.Add(new Button(() => SetKind(AgesFaceRig.ControlKind.Raw)) { text = "Raw controls" });
            row.Add(new Button(ResetValues) { text = "Reset" });
            row.Add(new Button(SavePose) { text = "Save pose" });
            row.Add(new Button(LoadPose) { text = "Load pose" });
            content.Add(row);

            var record = new VisualElement();
            record.style.flexDirection = FlexDirection.Row;
            var clipField = new ObjectField("Clip") { objectType = typeof(AnimationClip), value = clip };
            clipField.RegisterValueChangedCallback(e => clip = e.newValue as AnimationClip);
            clipField.style.flexGrow = 1;
            record.Add(clipField);
            var time = new FloatField("Time") { value = keyTime };
            time.RegisterValueChangedCallback(e => keyTime = Mathf.Max(0f, e.newValue));
            record.Add(time);
            record.Add(new Button(RecordKey) { text = "Record key" });
            content.Add(record);

            AddSearch(content, f => { _filter = f; Rebuild(); });
            _list = new ScrollView();
            _list.style.flexGrow = 1;
            content.Add(_list);
            Rebuild();
        }

        void SetFace(AgesFaceRig target)
        {
            EndPreview();
            face = target;
            Rebuild();
        }

        void EndPreview()
        {
            if (face == null || Application.isPlaying) return;
            if (_preview) face.RestoreBindPose();
            face.Release();
        }

        void SetKind(AgesFaceRig.ControlKind kind)
        {
            if (face == null) return;
            Undo.RecordObject(face, "Switch face control kind");
            face.Resize(kind);
            Changed();
        }

        void Changed()
        {
            Rebuild();
            Preview();
        }

        void Preview()
        {
            if (!_preview || face == null || Application.isPlaying) return;
            FaceRigSystem.EvaluateImmediate(face);
            SceneView.RepaintAll();
        }

        void Rebuild()
        {
            if (_list == null) return;
            _list.Clear();
            if (face == null || face.rig == null)
            {
                _list.Add(new Label("Select an object with a Face Rig component and a cooked rig."));
                return;
            }
            face.Resize(face.controlKind);
            var names = face.ControlNames;
            for (int i = 0; i < names.Length; i++)
            {
                if (_filter.Length > 0 && names[i].IndexOf(_filter, StringComparison.OrdinalIgnoreCase) < 0) continue;
                int index = i;
                // GUI controls may be two-sided.
                var slider = new Slider(names[i], face.controlKind == AgesFaceRig.ControlKind.Gui ? -1f : 0f, 1f)
                    { value = face.controls[i], showInputField = true };
                slider.RegisterValueChangedCallback(e =>
                {
                    Undo.RecordObject(face, "Set face control");
                    face.SetControl(face.controlKind, index, e.newValue);
                    EditorUtility.SetDirty(face);
                    Preview();
                });
                _list.Add(slider);
            }
        }

        void ResetValues()
        {
            if (face == null) return;
            Undo.RecordObject(face, "Reset face controls");
            Array.Clear(face.controls, 0, face.controls.Length);
            Changed();
        }

        void SavePose()
        {
            if (face == null || face.rig == null) return;
            string path = EditorUtility.SaveFilePanel("Save pose", Ages.EditorKit.AgesPaths.Ensure(Ages.EditorKit.AgesPaths.Shared("Face Rig")), "pose", "json");
            if (string.IsNullOrEmpty(path)) return;
            var names = face.ControlNames;
            var pose = new Pose { gui = face.controlKind == AgesFaceRig.ControlKind.Gui };
            for (int i = 0; i < names.Length && i < face.controls.Length; i++)
            {
                pose.names.Add(names[i]);
                pose.values.Add(face.controls[i]);
            }
            File.WriteAllText(path, JsonUtility.ToJson(pose, true));
        }

        void LoadPose()
        {
            if (face == null || face.rig == null) return;
            string path = EditorUtility.OpenFilePanel("Load pose", Ages.EditorKit.AgesPaths.Ensure(Ages.EditorKit.AgesPaths.Shared("Face Rig")), "json");
            if (string.IsNullOrEmpty(path)) return;
            var pose = JsonUtility.FromJson<Pose>(File.ReadAllText(path));
            if (pose == null) return;
            Undo.RecordObject(face, "Load face pose");
            face.Resize(pose.gui ? AgesFaceRig.ControlKind.Gui : AgesFaceRig.ControlKind.Raw);
            var names = face.ControlNames;
            for (int i = 0; i < pose.names.Count && i < pose.values.Count; i++)
            {
                int index = Array.IndexOf(names, pose.names[i]);
                if (index >= 0) face.SetControl(face.controlKind, index, pose.values[i]);
            }
            Changed();
        }

        // Keys every control of the face at `keyTime`, for a clip played by an Animator on the same object.
        void RecordKey()
        {
            if (face == null || clip == null) return;
            Undo.RecordObject(clip, "Record face controls");
            for (int i = 0; i < face.controls.Length; i++)
            {
                var binding = EditorCurveBinding.FloatCurve("", typeof(AgesFaceRig), $"controls.Array.data[{i}]");
                var curve = AnimationUtility.GetEditorCurve(clip, binding) ?? new AnimationCurve();
                int existing = Array.FindIndex(curve.keys, k => Mathf.Approximately(k.time, keyTime));
                if (existing >= 0) curve.RemoveKey(existing);
                curve.AddKey(keyTime, face.controls[i]);
                AnimationUtility.SetEditorCurve(clip, binding, curve);
            }
            EditorUtility.SetDirty(clip);
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Facerig.EditorTools
{
    /// <summary>Live values per stage, what each LOD keeps, and the evaluate time.</summary>
    public sealed unsafe class FaceRigDebugger : AgesWindow
    {
        Label _text;

        protected override string SystemName => AgesFacerigH.AGES_FACERIG_SYSTEM_NAME;
        protected override string SystemPackage => "com.twest.ages.facerig";
        protected override string DocsUrl => "Packages/com.twest.ages.facerig/Documentation~/index.md";
        protected override int RefreshMs => 100;

        [MenuItem("Window/AGES/Face Rig/Debugger")]
        [AgesTool("com.twest.ages.facerig", "Face Rig Debugger", Description = "Values and cost of live face rigs.", Order = 20)]
        static void Open() => GetWindow<FaceRigDebugger>().Show();

        void OnEnable() => titleContent = new GUIContent("Face Rig Debugger");

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            scroll.style.flexGrow = 1;
            _text = new Label();
            scroll.Add(_text);
            content.Add(scroll);
        }

        void OnSelectionChange() => Refresh();

        protected override void OnRefresh()
        {
            if (_text == null) return;
            var face = Selection.activeGameObject != null ? Selection.activeGameObject.GetComponent<AgesFaceRig>() : null;
            var s = new StringBuilder();
            s.AppendLine($"Faces: {FaceRigSystem.FaceCount}   last evaluate: {FaceRigSystem.LastMilliseconds:0.00} ms");
            if (face == null || face.rig == null || face.Instance.id == 0)
            {
                _text.text = s.Append("Select a live face (Play mode, or a Control Board preview).").ToString();
                return;
            }
            var handle = AgesFacerigLibrary.Handle;
            Stage(s, handle, face, AgesFacerigH.AGES_FACERIG_STAGE_GUI, "GUI", face.rig.guiNames);
            Stage(s, handle, face, AgesFacerigH.AGES_FACERIG_STAGE_RAW, "Raw", face.rig.rawNames);
            Stage(s, handle, face, AgesFacerigH.AGES_FACERIG_STAGE_CORRECTIVE, "Corrective", null);
            ulong id = face.rig.Register();
            var info = face.Info;
            for (uint lod = 0; lod < info.lod_count; lod++)
            {
                int joints = AgesFacerigLibrary.LodIndices(id, AgesFacerigH.AGES_FACERIG_KIND_JOINT, lod, info.joint_count).Length;
                int shapes = AgesFacerigLibrary.LodIndices(id, AgesFacerigH.AGES_FACERIG_KIND_BLEND_SHAPE, lod, info.blend_shape_count).Length;
                s.AppendLine($"LOD {lod}: {joints} joints, {shapes} blend shapes");
            }
            _text.text = s.ToString();
        }

        static void Stage(StringBuilder s, SystemHandle<AgesFacerigApi> handle, AgesFaceRig face, int stage, string title, string[] names)
        {
            uint count = 0;
            handle.Api.instance_get_values(handle.Context, face.Instance, stage, null, 0, &count);
            var values = new float[count];
            fixed (float* p = values)
                if (count > 0 && handle.Api.instance_get_values(handle.Context, face.Instance, stage, p, count, &count) < 0) return;
            s.AppendLine($"{title}:");
            for (int i = 0; i < values.Length; i++)
                if (values[i] != 0f) s.AppendLine($"  {(names != null && i < names.Length ? names[i] : "#" + i)} = {values[i]:0.###}");
        }
    }
}

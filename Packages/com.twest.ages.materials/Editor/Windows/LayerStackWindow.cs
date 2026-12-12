// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Text;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Materials.Editor
{
    /// <summary>
    /// A layered material's stack, top layer first, what it costs under a closure
    /// budget, and its generated HLSL. Isolating layers and viewing masks are not
    /// built yet.
    /// </summary>
    public sealed class LayerStackWindow : EditorWindow
    {
        AgesLayeredMaterial _material;
        VisualElement _stack;
        Label _cost;
        int _budget = (int)AgesMaterialsH.AGES_MAT_MAX_CLOSURES;

        [MenuItem("Window/AGES/Materials/Layer Stack")]
        static void Open() => GetWindow<LayerStackWindow>("Layer Stack");

        void CreateGUI()
        {
            var root = rootVisualElement;
            AgesStyles.Apply(root);

            var pick = new ObjectField("Material") { objectType = typeof(AgesLayeredMaterial), value = _material };
            pick.RegisterValueChangedCallback(e =>
            {
                _material = e.newValue as AgesLayeredMaterial;
                Refresh();
            });
            root.Add(pick);

            var budget = new SliderInt("Closure budget", 1, (int)AgesMaterialsH.AGES_MAT_MAX_CLOSURES)
            {
                value = _budget, showInputField = true,
                tooltip = "How many BSDFs a pixel may evaluate. Over it, operators are folded into blends.",
            };
            budget.RegisterValueChangedCallback(e =>
            {
                _budget = e.newValue;
                Refresh();
            });
            root.Add(budget);

            _stack = new ScrollView();
            _stack.AddToClassList("ages-grow");
            root.Add(_stack);
            _cost = new Label();
            _cost.AddToClassList("ages-muted");
            root.Add(_cost);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(Refresh) { text = "Refresh" });
            row.Add(new Button(CopyHlsl) { text = "Copy HLSL", tooltip = "The generated shader code of this stack" });
            root.Add(row);
            Refresh();
        }

        void Refresh()
        {
            if (_stack == null) return;
            _stack.Clear();
            _cost.text = "Pick a layered material.";
            if (_material == null) return;

            for (int i = _material.entries.Count - 1; i >= 0; --i)
            {
                var e = _material.entries[i];
                Object source = e.layer != null ? e.layer : (Object)e.subMaterial;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var name = new Button(() => Selection.activeObject = source)
                {
                    text = source != null ? source.name : "(empty)",
                };
                name.AddToClassList("ages-grow");
                row.Add(name);
                var how = new Label(i == 0 ? "base" : e.op.ToString().ToLowerInvariant()
                                    + (e.blend != null ? ", " + e.blend.name : "") + (e.disabled ? ", off" : ""));
                how.AddToClassList("ages-muted");
                row.Add(how);
                _stack.Add(row);
            }
            _cost.text = Compile(out var info, out _)
                ? $"{info.closure_count} closures, {info.slab_count} slabs, {info.texture_count} textures, " +
                  $"{info.folded_ops} folded, {info.param_f4_count * 16} parameter bytes, topology {info.topology_hash:x16}"
                : "This material does not compile; see its inspector.";
        }

        unsafe bool Compile(out AgesMatCompiled info, out string hlsl)
        {
            info = new AgesMatCompiled
            {
                size = (uint)sizeof(AgesMatCompiled),
                version = AgesMaterialsH.AGES_MAT_COMPILED_VERSION,
            };
            hlsl = null;
            AssetIds.Ensure(_material);
            if (!_material.RegisterAll() || !MaterialsSystem.TryGet(out var api, out var ctx)) return false;
            var options = new AgesMatCompileOptions
            {
                size = (uint)sizeof(AgesMatCompileOptions),
                version = AgesMaterialsH.AGES_MAT_COMPILE_OPTIONS_VERSION,
                max_closures = (uint)_budget,
                feature_mask = AgesMaterialsH.AGES_MAT_LAYER_ALL,
            };
            AgesMatCompiled result = info;
            if (api.material_compile(ctx, _material.Id, &options, &result) < 0) return false;
            info = result;

            ulong size;
            if (api.topology_hlsl(ctx, info.topology_hash, null, 0, &size) < 0) return true;
            var bytes = new byte[size];
            fixed (byte* p = bytes)
                if (api.topology_hlsl(ctx, info.topology_hash, p, size, &size) < 0) return true;
            hlsl = Encoding.UTF8.GetString(bytes, 0, (int)size - 1);
            return true;
        }

        void CopyHlsl()
        {
            if (_material != null && Compile(out _, out var hlsl) && hlsl != null)
            {
                EditorGUIUtility.systemCopyBuffer = hlsl;
                ShowNotification(new GUIContent("HLSL copied"));
            }
            else ShowNotification(new GUIContent("Nothing to copy"));
        }
    }
}

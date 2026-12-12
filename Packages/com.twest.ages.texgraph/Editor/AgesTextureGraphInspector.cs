// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>The component's fields, plus one control per graph parameter.</summary>
    [CustomEditor(typeof(AgesTextureGraph))]
    public sealed class AgesTextureGraphInspector : AgesInspector
    {
        VisualElement _parameters;

        AgesTextureGraph Component => (AgesTextureGraph)target;

        protected override void BuildBody(VisualElement body)
        {
            AddFields(body, "overrides");
            _parameters = new VisualElement();
            body.Add(_parameters);
            body.Add(new Button(() => { Component.Rebuild(); EditorApplication.QueuePlayerLoopUpdate(); })
                { text = "Rebuild", tooltip = "Recompile the graph asset and evaluate again" });
            body.TrackPropertyValue(serializedObject.FindProperty("graph"), _ => ShowParameters());
            ShowParameters();
        }

        protected override IEnumerable<AgesIssue> Validate(UnityEngine.Object item)
        {
            var component = (AgesTextureGraph)item;
            if (component.graph == null)
            {
                yield return AgesIssue.Warning("No texture graph is assigned: assign a Texture Graph asset.", item).WithAssignOrCreateAsset<TextureGraphAsset>(item, "graph");
                yield break;
            }
            foreach (var o in component.overrides)
                if (component.graph.parameters.Find(p => p.name == o.parameter) == null)
                    yield return AgesIssue.Warning($"The graph has no parameter '{o.parameter}': remove the override, or add that parameter to the graph.", item)
                        .WithFix("Remove overrides of missing parameters", () => AgesUndo.Modify(item, "Remove stale overrides", () => component.overrides.RemoveAll(x => component.graph.parameters.Find(p => p.name == x.parameter) == null)));
        }

        void ShowParameters()
        {
            _parameters.Clear();
            var graph = Component.graph;
            if (graph == null) return;
            foreach (var parameter in graph.parameters)
            {
                var row = new VisualElement { style = { flexDirection = FlexDirection.Row } };
                int at = Component.overrides.FindIndex(o => o.parameter == parameter.name);
                var field = Control(parameter, at < 0 ? parameter.value : Component.overrides[at].value);
                field.style.flexGrow = 1;
                row.Add(field);
                string name = parameter.name;
                row.Add(new Button(() => ResetParameter(name))
                    { text = "Reset", tooltip = "Use the value stored in the graph" });
                _parameters.Add(row);
            }
        }

        VisualElement Control(TextureGraphParameter p, Vector4 v)
        {
            string name = p.name;
            bool ranged = p.max > p.min;
            switch (p.type)
            {
                case (int)AgesTexgraphH.AGES_TG_TYPE_FLOAT when ranged:
                    return Hook(new Slider(name, p.min, p.max) { value = v.x, showInputField = true },
                                x => new Vector4(x, 0, 0, 0), name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_FLOAT:
                    return Hook(new FloatField(name) { value = v.x }, x => new Vector4(x, 0, 0, 0), name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_FLOAT2:
                    return Hook(new Vector2Field(name) { value = v }, x => (Vector4)x, name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_FLOAT3:
                    return Hook(new Vector3Field(name) { value = v }, x => (Vector4)x, name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_FLOAT4:
                    return Hook(new Vector4Field(name) { value = v }, x => x, name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_COLOR:
                    // The graph holds linear colour; the field shows it in display space.
                    return Hook(new ColorField(name) { value = ((Color)v).gamma, hdr = false },
                                x => (Vector4)x.linear, name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_BOOL:
                    return Hook(new Toggle(name) { value = v.x != 0 }, x => new Vector4(x ? 1 : 0, 0, 0, 0), name);
                case (int)AgesTexgraphH.AGES_TG_TYPE_INT:
                case (int)AgesTexgraphH.AGES_TG_TYPE_ENUM:
                    return Hook(new IntegerField(name) { value = Mathf.RoundToInt(v.x) },
                                x => new Vector4(x, 0, 0, 0), name);
                default:
                    return new Label($"{name}: edit this parameter on the graph asset");
            }
        }

        VisualElement Hook<T>(BaseField<T> field, System.Func<T, Vector4> convert, string name)
        {
            field.RegisterValueChangedCallback(e =>
            {
                Undo.RecordObject(Component, "Set Texture Graph Parameter");
                Component.SetParameter(name, convert(e.newValue));
                Changed();
            });
            return field;
        }

        void ResetParameter(string name)
        {
            Undo.RecordObject(Component, "Reset Texture Graph Parameter");
            Component.overrides.RemoveAll(o => o.parameter == name);
            Changed();
            Component.Rebuild();
            ShowParameters();
        }

        void Changed()
        {
            EditorUtility.SetDirty(Component);
            PrefabUtility.RecordPrefabInstancePropertyModifications(Component);
            EditorApplication.QueuePlayerLoopUpdate();
            serializedObject.Update();
            Revalidate();
        }
    }
}

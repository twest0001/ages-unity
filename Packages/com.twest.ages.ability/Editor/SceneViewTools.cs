// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ability.EditorTools
{
    /// <summary>Labels over live ability actors in the Scene view.</summary>
    static class ActorGizmos
    {
        const string ShowKey = "ages.ability.labels";

        public static bool ShowAll
        {
            get => EditorPrefs.GetBool(ShowKey, false);
            set
            {
                EditorPrefs.SetBool(ShowKey, value);
                SceneView.RepaintAll();
            }
        }

        [DrawGizmo(GizmoType.Selected | GizmoType.NonSelected | GizmoType.Pickable)]
        static void Draw(AbilityActor actor, GizmoType type)
        {
            bool selected = (type & GizmoType.Selected) != 0;
            if (!selected && !ShowAll) return;
            var anchor = actor.CueAnchor.position;
            Gizmos.color = new Color(0.4f, 0.8f, 1f, 0.8f);
            Gizmos.DrawWireSphere(anchor, 0.15f);
            if (!actor.IsRegistered || actor.schema == null) return;
            var text = new StringBuilder(actor.name);
            foreach (var a in actor.schema.attributes.Where(a => !a.meta).Take(selected ? 8 : 2))
                text.Append('\n').Append(a.name).Append(' ').Append(actor.Get(a.name).ToString("0.#"));
            Handles.Label(anchor + Vector3.up * 1.2f, text.ToString(), EditorStyles.helpBox);
        }
    }

    [Overlay(typeof(SceneView), "ages-abilities", "AGES Abilities")]
    sealed class AbilitiesOverlay : Overlay
    {
        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement { style = { minWidth = 170 } };
            var labels = new Toggle("Label all actors") { value = ActorGizmos.ShowAll };
            labels.RegisterValueChangedCallback(e => ActorGizmos.ShowAll = e.newValue);
            root.Add(labels);
            root.Add(new Button(AbilityDebuggerWindow.Open) { text = "Ability Debugger" });
            root.Add(new Button(EffectSimulatorWindow.Open) { text = "Effect Simulator" });
            return root;
        }
    }
}

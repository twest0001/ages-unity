// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vfx.Editor
{
    static class VfxMenus
    {
        [MenuItem("GameObject/AGES/VFX/Effect", false, 10)]
        static void CreateEffectObject(MenuCommand command)
        {
            var go = new GameObject("VFX Effect");
            go.AddComponent<VfxInstance>().effect = Selection.activeObject as VfxEffect;
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create VFX Effect");
            Selection.activeGameObject = go;
        }
    }

    [CustomEditor(typeof(VfxInstance))]
    sealed class VfxInstanceEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var instance = (VfxInstance)target;
            var buttons = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            buttons.Add(new Button(instance.Play) { text = "Play" });
            buttons.Add(new Button(instance.Stop) { text = "Stop" });
            buttons.Add(new Button(instance.Kill) { text = "Kill" });
            buttons.Add(new Button(instance.Restart) { text = "Restart" });
            body.Add(buttons);
        }
    }
}

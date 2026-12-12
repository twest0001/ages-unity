// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Custom.EditorTools
{
    [AgesCapture(520, 360)]
    sealed class CustomCharacterDebuggerWindow : AgesWindow
    {
        Label m_Text;

        protected override string SystemName => CustomLibrary.Name;
        protected override string SystemPackage => CustomLibrary.PackageName;
        protected override int RefreshMs => 250;

        [MenuItem("Window/AGES/Custom Characters/Character Debugger")]
        [AgesTool("com.twest.ages.custom", "Character Debugger", Description = "Queued and built characters, build times and memory")]
        static void Open() => GetWindow<CustomCharacterDebuggerWindow>("Character Debugger");

        protected override void BuildContent(VisualElement content)
        {
            var scroll = new ScrollView();
            m_Text = new Label();
            m_Text.style.whiteSpace = WhiteSpace.Normal;
            scroll.Add(m_Text);
            content.Add(scroll);
        }

        protected override void OnRefresh()
        {
            var text = new System.Text.StringBuilder();
            var active = CustomCharacterWorld.Active;
            text.AppendLine($"Queued: {CustomCharacterWorld.QueuedCount}   Building: {(active != null ? active.name : "none")}   " +
                            $"Budget: {CustomCharacterWorld.BudgetMilliseconds} ms per frame");
            foreach (var c in CustomCharacterWorld.Characters)
                if (c != null)
                    text.AppendLine($"{c.name}: {c.LastBuildMilliseconds:0.0} ms, {EditorUtility.FormatBytes((long)c.LastBuildBytes)} {c.Status}");
            m_Text.text = text.ToString();
        }
    }
}

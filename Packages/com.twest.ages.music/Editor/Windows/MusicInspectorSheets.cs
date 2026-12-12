// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Music.EditorTools
{
    /// <summary>
    /// A page of inspectors, for documentation screenshots: the editors of the first
    /// assets or scene objects of each music type, stacked in one window.
    /// </summary>
    internal abstract class MusicInspectorSheet : AgesWindow
    {
        protected override string SystemName => MusicSystem.Name;
        protected override string SystemPackage => MusicStyles.Package;
        protected override string DocsUrl => MusicStyles.Docs;

        protected abstract IEnumerable<Object> Targets();

        protected override void BuildContent(VisualElement content)
        {
            content.With();
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);
            foreach (var target in Targets().Where(t => t != null))
            {
                var card = new AgesCard($"{target.GetType().Name.Replace("Ages", "")}: {target.name}");
                var editor = UnityEditor.Editor.CreateEditor(target);
                var inspector = editor.CreateInspectorGUI();
                // The inspector styles itself with the editor's skin; follow the window's (screenshots of both).
                bool light = false;
                for (var up = content.parent; up != null; up = up.parent) light |= up.ClassListContains("ages-light");
                inspector.EnableInClassList("ages-dark", !light);
                inspector.EnableInClassList("ages-light", light);
                if (light)
                {
                    var dark = AgesStyles.LoadUss("com.twest.ages.editor", "Editor/Styles/AgesDark.uss");
                    var lightSheet = AgesStyles.LoadUss("com.twest.ages.editor", "Editor/Styles/AgesLight.uss");
                    if (dark != null) inspector.styleSheets.Remove(dark);
                    if (lightSheet != null && !inspector.styleSheets.Contains(lightSheet)) inspector.styleSheets.Add(lightSheet);
                }
                card.Add(inspector);
                scroll.Add(card);
            }
        }

        protected static T FirstAsset<T>() where T : Object
        {
            string guid = AssetDatabase.FindAssets("t:" + typeof(T).Name).FirstOrDefault();
            return guid == null ? null : AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(guid));
        }
    }

    [AgesCapture(520, 1500, Name = "music-inspectors-assets")]
    internal sealed class MusicAssetInspectorSheet : MusicInspectorSheet
    {
        protected override string Title => "Music assets";
        protected override IEnumerable<Object> Targets() => new Object[] { FirstAsset<AgesSong>(), FirstAsset<AgesInstrument>(), FirstAsset<AgesPattern>() };
    }

    [AgesCapture(520, 1500, Name = "music-inspectors-components")]
    internal sealed class MusicComponentInspectorSheet : MusicInspectorSheet
    {
        protected override string Title => "Music components";
        protected override IEnumerable<Object> Targets() => new Object[]
        {
            Object.FindAnyObjectByType<AgesMusicPlayer>(), Object.FindAnyObjectByType<AgesMusicClock>(),
            Object.FindAnyObjectByType<AgesMusicBeatSync>(), Object.FindAnyObjectByType<AgesMusicWorld>(),
        };
    }
}

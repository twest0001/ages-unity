// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Credits
{
    /// <summary>
    /// The in-game credits list. Give it the generated credits text (Assets/AGES/Credits/credits-ingame.txt) and it scrolls it
    /// up the screen, or read <see cref="Text"/> and show it in your own UI. Works with no UI set up.
    /// </summary>
    [AddComponentMenu("AGES/Credits/Credits Roll")]
    [Icon("Packages/com.twest.ages.credits/Editor/Icons/CreditsRoll.png")]
    [HelpURL("Packages/com.twest.ages.credits/Documentation~/index.md")]
    public sealed class CreditsRoll : MonoBehaviour
    {
        [Tooltip("The generated credits text (Assets/AGES/Credits/credits-ingame.txt).")]
        public TextAsset credits;
        [Tooltip("Scroll speed in points per second.")]
        [Min(1f)] public float speed = 40f;
        [Tooltip("Text size in points.")]
        [Min(8)] public int fontSize = 26;
        [Tooltip("Draw the list on screen. Turn off to show Text in your own UI.")]
        public bool drawOnScreen = true;
        [Tooltip("Start again from the bottom when the list has scrolled off.")]
        public bool loop = true;

        float _offset;
        GUIStyle _style;

        /// <summary>The credits text, or an empty string when none is assigned.</summary>
        public string Text => credits != null ? credits.text : "";

        /// <summary>Scroll position in points from the start; 0 is the bottom of the screen.</summary>
        public float Offset => _offset;

        void OnEnable() => _offset = 0f;

        void Update() => _offset += speed * Time.unscaledDeltaTime;

        void OnGUI()
        {
            if (!drawOnScreen || credits == null) return;
            _style ??= new GUIStyle(GUI.skin.label) { alignment = TextAnchor.UpperCenter, wordWrap = true, richText = false };
            _style.fontSize = fontSize;
            float width = Mathf.Min(Screen.width - 40f, 900f);
            float height = _style.CalcHeight(new GUIContent(Text), width);
            float total = Screen.height + height;
            if (_offset > total)
            {
                if (loop) _offset = 0f; else return;
            }
            GUI.Label(new Rect((Screen.width - width) * 0.5f, Screen.height - _offset, width, height), Text, _style);
        }
    }
}

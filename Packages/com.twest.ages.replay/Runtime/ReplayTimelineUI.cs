// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Replay
{
    /// <summary>The in-game transport bar of a ReplayPlayer (UI Toolkit).</summary>
    [AddComponentMenu("AGES/Replay/Replay Timeline UI")]
    [RequireComponent(typeof(UIDocument))]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayPlayer.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplayTimelineUI : MonoBehaviour
    {
        [Tooltip("Replay player this timeline controls.")]
        public ReplayPlayer player;

        PanelSettings _ownSettings;

        public ReplayTimelineView View { get; private set; }

        void OnEnable()
        {
            var document = GetComponent<UIDocument>();
            if (document.panelSettings == null)
            {
                _ownSettings = CreatePanelSettings();
                document.panelSettings = _ownSettings;
            }
            var root = document.rootVisualElement;
            root.Clear();
            View = new ReplayTimelineView(root, player);
        }

        void OnDestroy()
        {
            if (_ownSettings != null) Destroy(_ownSettings);
        }

        /// <summary>Panel settings with the default runtime theme, scaled for 1920×1080.</summary>
        public static PanelSettings CreatePanelSettings()
        {
            var settings = ScriptableObject.CreateInstance<PanelSettings>();
            settings.themeStyleSheet = Resources.Load<ThemeStyleSheet>("AgesReplay/ReplayTheme");
            settings.scaleMode = PanelScaleMode.ScaleWithScreenSize;
            settings.referenceResolution = new Vector2Int(1920, 1080);
            settings.screenMatchMode = PanelScreenMatchMode.MatchWidthOrHeight;
            settings.match = 0.5f;
            return settings;
        }

        void Update()
        {
            if (View == null) return;
            if (!ReferenceEquals(View.Backend, player)) View.Backend = player;
            else View.Refresh();
        }
    }
}

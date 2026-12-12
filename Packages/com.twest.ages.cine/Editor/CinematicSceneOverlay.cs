// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Editor
{
    /// <summary>
    /// Scene view overlay for cinematics: the shot at the playhead, the time, a scrub bar, and transport
    /// buttons. Play, pause and stop drive the player in Play mode; scrubbing also moves the playhead of
    /// the Cinematic Editor window.
    /// </summary>
    [Overlay(typeof(SceneView), "AGES Cinematics", true)]
    [Icon("Packages/com.twest.ages.cine/Editor/Icons/AgesCineComponent.png")]
    internal sealed class CinematicSceneOverlay : Overlay
    {
        VisualElement _root;
        Label _title, _shot, _time;
        Slider _scrub;
        Button _play;
        Toggle _preview;
        bool _suppress;
        IVisualElementScheduledItem _poll;

        public override VisualElement CreatePanelContent()
        {
            _root = new VisualElement { style = { width = 260 } };
            _title = new Label { style = { unityFontStyleAndWeight = FontStyle.Bold } };
            _shot = new Label { tooltip = "The camera shot at the playhead: the camera cut with the highest order." };
            _time = new Label { tooltip = "Playhead time and frame." };
            _scrub = new Slider(0, 1) { tooltip = "Drag to move the playhead. In Play mode this scrubs the player." };
            _scrub.RegisterValueChangedCallback(e =>
            {
                if (!_suppress) CineEditorContext.SetPlayhead(e.newValue, this);
            });
            var bar = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            bar.Add(new Button(() => Step(-1)) { text = "◀", tooltip = "One frame back" });
            _play = new Button(TogglePlay) { text = "Play", tooltip = "Play or pause the player (Play mode)" };
            bar.Add(_play);
            bar.Add(new Button(Stop) { text = "Stop", tooltip = "Stop the player and restore the scene (Play mode)" });
            bar.Add(new Button(() => Step(1)) { text = "▶", tooltip = "One frame forward" });
            _preview = new Toggle("Preview") { tooltip = "Scrub the scene objects in the editor; turning it off restores them. Needs a Cinematic Player in the scene that uses this sequence." };
            _preview.RegisterValueChangedCallback(e =>
            {
                if (_suppress) return;
                if (!CineEditorContext.SetPreview(e.newValue, this) && e.newValue) _preview.SetValueWithoutNotify(false);
            });
            _root.Add(_title); _root.Add(_shot); _root.Add(_time); _root.Add(_scrub); _root.Add(bar); _root.Add(_preview);
            CineEditorContext.Changed += OnChanged;
            _root.RegisterCallback<DetachFromPanelEvent>(_ => CineEditorContext.Changed -= OnChanged);
            _poll = _root.schedule.Execute(Refresh).Every(100);
            Refresh();
            return _root;
        }

        void OnChanged(object source) => Refresh();

        void Step(int frames)
        {
            var s = CineEditorContext.Sequence;
            if (!s) return;
            CineEditorContext.SetPlayhead(CineEditorContext.Playhead + frames * CineEditorContext.FrameSeconds(s), this);
        }

        void TogglePlay()
        {
            var p = CineEditorContext.Player;
            if (p == null) return;
            if (p.IsPlaying) p.Pause(); else p.Play();
        }

        void Stop() => CineEditorContext.Player?.Stop();

        void Refresh()
        {
            if (_root == null) return;
            var s = CineEditorContext.Sequence;
            var player = CineEditorContext.Player;
            _title.text = s ? s.name : "No cinematic sequence";
            if (!s)
            {
                _shot.text = "Select a Cinematic Sequence or Player.";
                _time.text = "";
                _scrub.SetEnabled(false);
                _play.SetEnabled(false);
                return;
            }
            double t = CineEditorContext.Playhead;
            if (player != null && player.IsPlaying) { t = player.TimeSeconds; }
            double tps = Math.Max(1e-9, s.TicksPerSecond);
            double length = s.endTick / tps;
            _suppress = true;
            _scrub.lowValue = (float)(s.startTick / tps);
            _scrub.highValue = (float)Math.Max(length, _scrub.lowValue + 0.01);
            _scrub.SetValueWithoutNotify((float)t);
            _suppress = false;
            _scrub.SetEnabled(true);
            _preview.SetEnabled(!Application.isPlaying);
            _suppress = true; _preview.SetValueWithoutNotify(CineEditorContext.PreviewActive); _suppress = false;
            _play.SetEnabled(player != null);
            _play.text = player != null && player.IsPlaying ? "Pause" : "Play";
            _play.tooltip = player == null ? "Enter Play mode with a Cinematic Player that uses this sequence to play it." : "Play or pause the player";
            _shot.text = CineShots.ShotAt(s, (int)Math.Round(t * tps), out var shot, out _) ? "Shot: " + shot : "Shot: none";
            _time.text = $"{CineEditorContext.Format(t)} / {CineEditorContext.Format(length)}   frame {(int)Math.Round(t / CineEditorContext.FrameSeconds(s))}";
        }
    }
}

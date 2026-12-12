// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Editor
{
    [CustomEditor(typeof(CinematicPlayer))]
    internal sealed class CinematicPlayerInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var transport = new VisualElement { style = { flexDirection = FlexDirection.Row } };
            var player = (CinematicPlayer)target;
            transport.Add(new Button(player.Play) { text = "Play", tooltip = "Play or resume (play mode)" });
            transport.Add(new Button(player.Pause) { text = "Pause", tooltip = "Hold the current frame (play mode)" });
            transport.Add(new Button(player.Stop) { text = "Stop", tooltip = "Stop and restore (play mode)" });
            transport.SetEnabled(Application.isPlaying);
            header.Add(transport);
            header.Add(new Button(() => CinematicEditorWindow.Open(player.sequence))
            {
                text = "Open in Cinematic Editor", tooltip = "Edit this player's sequence on a timeline",
            });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) =>
            CinematicChecks.Player((CinematicPlayer)target);
    }

    [CustomEditor(typeof(CinematicSequence))]
    internal sealed class CinematicSequenceInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var s = (CinematicSequence)target;
            if (s.TicksPerSecond > 0)
                header.Add(new Label($"{(s.endTick - s.startTick) / s.TicksPerSecond:0.###} s, {s.tracks.Count} tracks, " +
                                     $"{s.bindings.Count} bindings"));
            header.Add(new Button(() => CinematicEditorWindow.Open(s))
            {
                text = "Open in Cinematic Editor", tooltip = "Edit this sequence on a timeline",
            });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) =>
            CinematicChecks.Sequence((CinematicSequence)target);
    }
}

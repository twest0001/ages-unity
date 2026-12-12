// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Dialog.EditorTools
{
    [CustomEditor(typeof(DialogueRunner))]
    [CanEditMultipleObjects]
    public sealed class DialogueRunnerEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            if (targets.Length > 1) return;
            var live = new Label();
            live.AddToClassList("ages-muted");
            body.Add(live);
            body.Add(new Button(() => DialogueDebuggerWindow.Open()) { text = "Open in debugger" });
            live.schedule.Execute(() =>
            {
                var runner = (DialogueRunner)target;
                live.text = !EditorApplication.isPlaying || runner == null ? ""
                    : $"{runner.Status}: {runner.CurrentLine.speaker} {runner.CurrentLine.text}";
            }).Every(200);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var runner = (DialogueRunner)target;
            if (runner.asset == null)
                yield return AgesIssue.Warning("Assign a dialogue (Create > AGES > Dialogue > Dialogue).", runner).WithAssignOrCreateAsset<DialogueAsset>(runner, "asset");
            else if (!runner.asset.HasEntry(runner.entry))
            {
                var issue = AgesIssue.Error($"'{runner.asset.name}' has no entry point '{runner.entry}'.", runner).At("entry");
                if (runner.asset.entries.Count > 0)
                {
                    string first = runner.asset.entries[0].name;
                    issue.WithFix($"Use '{first}'", () => AgesUndo.Modify(runner, "Set Entry Point", () => runner.entry = first));
                }
                yield return issue;
            }
        }
    }

    [CustomEditor(typeof(DialogueParticipant))]
    [CanEditMultipleObjects]
    public sealed class DialogueParticipantEditor : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var participant = (DialogueParticipant)target;
            if (string.IsNullOrEmpty(participant.participantId))
                yield return AgesIssue.Warning("Set the participant id: the speaker name the dialogue uses.", participant)
                    .At("participantId")
                    .WithFix("Use the object's name", () =>
                        AgesUndo.Modify(participant, "Set Participant Id", () => participant.participantId = participant.name));
        }
    }

    /// <summary>Every task gets the AGES header; its fields are the default ones.</summary>
    [CustomEditor(typeof(DialogueTask), true)]
    [CanEditMultipleObjects]
    public sealed class DialogueTaskEditor : AgesInspector { }
}

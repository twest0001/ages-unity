// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Dialog
{
    /// <summary>
    /// Host code run by an Action node or a task effect. Derive from it, add
    /// [CreateAssetMenu] and [Icon], and call one of the context's finishing methods,
    /// now or later. The conversation waits until then.
    /// </summary>
    [HelpURL("Packages/com.twest.ages.dialog/README.md")]
    public abstract class DialogueTask : ScriptableObject
    {
        public abstract void Execute(DialogueTaskContext context);
    }

    /// <summary>
    /// One run of one task. For an Action node the way it finishes says where the
    /// conversation goes next; for a task effect only Abort differs from Complete.
    /// Calls after the first, or after the conversation moved on, are ignored.
    /// </summary>
    public sealed class DialogueTaskContext
    {
        readonly Action<DialogueTaskContext, AgesDialogResult> _finish;

        internal DialogueTaskContext(DialogueRunner runner, DialogueAsset asset, uint nodeId, int data, int param,
                                     Action<DialogueTaskContext, AgesDialogResult> finish)
        {
            Runner = runner;
            Asset = asset;
            NodeId = nodeId;
            Data = data;
            Param = param;
            _finish = finish;
        }

        public DialogueRunner Runner { get; }
        public DialogueAsset Asset { get; }
        public uint NodeId { get; }
        /// <summary>The effect's data, or the node's user data.</summary>
        public int Data { get; }
        /// <summary>Repeat index of the choice that led here.</summary>
        public int Param { get; }
        public bool IsFinished { get; private set; }

        /// <summary>What the node's kind does.</summary>
        public void Complete() => Finish(AgesDialogH.AGES_DIALOG_RESULT_DEFAULT);
        public void Advance() => Finish(AgesDialogH.AGES_DIALOG_RESULT_ADVANCE);
        /// <summary>Go to a node of the same asset that an entry point can reach; no requirement check.</summary>
        public void AdvanceTo(uint nodeId) => Finish(AgesDialogH.AGES_DIALOG_RESULT_ADVANCE_TO, nodeId);
        /// <summary>Show a line and wait for a choice; null keeps the node's speaker or text.</summary>
        public void Pause(string speaker = null, string text = null) =>
            Finish(AgesDialogH.AGES_DIALOG_RESULT_PAUSE, 0, DialogueWorld.AddName(speaker), DialogueWorld.AddText(text));
        public void ReturnToLastChoice() => Finish(AgesDialogH.AGES_DIALOG_RESULT_RETURN_LAST);
        public void ReturnToCurrentChoice() => Finish(AgesDialogH.AGES_DIALOG_RESULT_RETURN_CURRENT);
        public void ReturnToStart() => Finish(AgesDialogH.AGES_DIALOG_RESULT_RETURN_START);
        /// <summary>End the conversation; the node's effects are skipped.</summary>
        public void Abort() => Finish(AgesDialogH.AGES_DIALOG_RESULT_ABORT);

        void Finish(int type, uint nodeId = 0, uint speaker = 0, uint text = 0)
        {
            if (IsFinished) return;
            IsFinished = true;
            _finish(this, new AgesDialogResult { type = type, node_id = nodeId, speaker_id = speaker, text_id = text });
        }
    }
}

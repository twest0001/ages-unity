// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Dialog
{
    /// <summary>A speaker in the scene: the object behind a node's speaker name.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable/OnDisable keep the registry
    [AddComponentMenu("AGES/Dialogue/Dialogue Participant")]
    [Icon("Packages/com.twest.ages.dialog/Editor/Icons/DialogueParticipant.png")]
    [HelpURL("Packages/com.twest.ages.dialog/README.md")]
    public sealed class DialogueParticipant : MonoBehaviour
    {
        static readonly List<DialogueParticipant> s_Live = new List<DialogueParticipant>();

        [Tooltip("The speaker name the dialogue's nodes use.")]
        public string participantId = "";
        [Tooltip("The name shown to the player. Empty: the id.")]
        public string displayName = "";

        public string DisplayName => string.IsNullOrEmpty(displayName) ? participantId : displayName;

        /// <summary>Raised on this object for every line it speaks.</summary>
        public event Action<DialogueRunner, DialogueLine> LineSpoken;

        public static DialogueParticipant Find(uint nameId)
        {
            if (nameId == 0) return null;
            foreach (var p in s_Live)
                if (p != null && DialogueAsset.NameIdOrZero(p.participantId) == nameId) return p;
            return null;
        }

        internal void Speak(DialogueRunner runner, in DialogueLine line) => LineSpoken?.Invoke(runner, line);

        void OnEnable()
        {
            if (!s_Live.Contains(this)) s_Live.Add(this);
        }

        void OnDisable() => s_Live.Remove(this);
    }
}

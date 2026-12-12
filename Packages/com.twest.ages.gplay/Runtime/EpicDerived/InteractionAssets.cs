// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayInteractions (task properties); PropertyBindingUtils (copy types); SmartObjects slot tags
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gameplay
{
    public enum InteractionTaskType { ModifySlotTag = 1, SendSlotEvent = 2, SetSlotEnabled = 3, ListenSlotEvent = 4, SyncTagState = 5, SyncTagTransition = 6, FindSlot = 7 }

    [Serializable]
    public class InteractionTask
    {
        [Tooltip("The state machine's host task kind; unique in this interaction.")]
        public string taskKind = "task";
        [Tooltip("What the task does with a slot: change its tags, send or listen for an event, enable it, sync tag state, or find a slot.")]
        public InteractionTaskType type = InteractionTaskType.ModifySlotTag;
        [Tooltip("Modify policy, or for Send Slot Event the trigger.")]
        public int policy;
        [Tooltip("Remove the tag instead of adding it.")]
        public bool removeTag;
        [Tooltip("Treat the task being stopped from outside as a failure.")]
        public bool externalStopIsFailure = true;
        [Tooltip("Whether the task turns the slot on or off.")]
        public bool enable = true;
        [Tooltip("Tag the task adds, removes, syncs or looks for.")]
        public string tag;
        [Tooltip("Tag the state moves to, for tag transitions.")]
        public string tagTo;
        [Tooltip("Name of the event the task sends or listens for.")]
        public string eventId;
        [Tooltip("Look slots up by their link tag instead of by their own tags.")]
        public bool byLinkTag;
        [Tooltip("Act on the slot a Find Slot task found; empty for the session's own slot.")]
        public string targetFindKind;
        [Tooltip("Index of the output parameter the task writes its result to.")]
        public int outParameter;
    }

    [Serializable]
    public class SlotLink
    {
        [Tooltip("Tag that selects this link.")]
        public string tag;
        [Tooltip("Index of the slot this link points to.")]
        public int slot;
    }

    [Serializable]
    public class ObjectSlot
    {
        [Tooltip("Activity tags this slot offers.")]
        public string[] activityTags = new string[0];
        [Tooltip("Links from tags to other slots.")]
        public List<SlotLink> links = new List<SlotLink>();
    }

    /// <summary>Builds a copy batch over flat memory blocks, for code that binds structs.</summary>
    public class CopyBatchBuilder
    {
        readonly List<AgesGplayBindCopyDef> m_Copies = new List<AgesGplayBindCopyDef>();

        public CopyBatchBuilder Add(int sourceBlock, int sourceOffset, int targetBlock, int targetOffset, uint copyType, int plainSize = 0)
        {
            m_Copies.Add(new AgesGplayBindCopyDef
            {
                src_block = (uint)sourceBlock,
                dst_block = (uint)targetBlock,
                src_offset = (uint)sourceOffset,
                dst_offset = (uint)targetOffset,
                copy_type = copyType,
                size = (uint)plainSize,
            });
            return this;
        }

        public byte[] Build(int blockCount)
        {
            var blob = new List<byte>();
            BlobBytes.Add(blob, new AgesGplayBindHeader
            {
                magic = AgesGplayDefsH.AGES_GPLAY_BIND_MAGIC,
                version = AgesGplayDefsH.AGES_GPLAY_ASSET_VERSION,
                copy_count = (uint)m_Copies.Count,
                block_count = (uint)blockCount,
            });
            foreach (var c in m_Copies) BlobBytes.Add(blob, c);
            return BlobBytes.Finish(blob);
        }
    }
}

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
        public InteractionTaskType type = InteractionTaskType.ModifySlotTag;
        [Tooltip("Modify policy, or for Send Slot Event the trigger.")]
        public int policy;
        public bool removeTag;
        public bool externalStopIsFailure = true;
        public bool enable = true;
        public string tag;
        public string tagTo;
        public string eventId;
        public bool byLinkTag;
        [Tooltip("Act on the slot a Find Slot task found; empty for the session's own slot.")]
        public string targetFindKind;
        public int outParameter;
    }

    [Serializable]
    public class SlotLink
    {
        public string tag;
        public int slot;
    }

    [Serializable]
    public class ObjectSlot
    {
        public string[] activityTags = new string[0];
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

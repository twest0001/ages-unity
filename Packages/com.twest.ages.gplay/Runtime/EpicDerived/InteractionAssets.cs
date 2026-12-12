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

    /// <summary>What using a smart object slot does: a behavior or a state machine.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Interaction")]
    public class InteractionAsset : GameplayAsset
    {
        public bool useStateMachine;
        public ulong behaviorId;
        public ulong stateMachineId;
        public List<InteractionTask> tasks = new List<InteractionTask>();

        protected override byte[] Cook()
        {
            var blob = new List<byte>();
            BlobBytes.Add(blob, new AgesGplayInteractionHeader
            {
                magic = AgesGplayDefsH.AGES_GPLAY_INTERACTION_MAGIC,
                version = AgesGplayDefsH.AGES_GPLAY_ASSET_VERSION,
                task_count = (uint)tasks.Count,
                flags = useStateMachine ? AgesGplayDefsH.AGES_GPLAY_INTERACTION_HSM : AgesGplayDefsH.AGES_GPLAY_INTERACTION_BEHAVIOR,
                behavior_def_id = useStateMachine ? 0UL : behaviorId,
                hsm_asset_id = useStateMachine ? stateMachineId : 0UL,
            });
            foreach (var t in tasks)
                BlobBytes.Add(blob, new AgesGplayInteractionTaskDef
                {
                    task_kind = AgesCore.NameId(t.taskKind),
                    type = (uint)t.type,
                    policy = (uint)t.policy,
                    tag_op = t.removeTag ? AgesGplayDefsH.AGES_GPLAY_TAG_OP_REMOVE : AgesGplayDefsH.AGES_GPLAY_TAG_OP_ADD,
                    flags = (t.externalStopIsFailure ? AgesGplayDefsH.AGES_GPLAY_ITASKF_EXTERNAL_STOP_IS_FAILURE : 0u)
                        | (t.enable ? AgesGplayDefsH.AGES_GPLAY_ITASKF_ENABLE : 0u),
                    tag = Tag(t.tag),
                    tag_to = Tag(t.tagTo),
                    event_id = Tag(t.eventId),
                    reference = t.byLinkTag ? AgesGplayDefsH.AGES_GPLAY_SLOT_BY_LINK_TAG : AgesGplayDefsH.AGES_GPLAY_SLOT_BY_ACTIVITY_TAG,
                    target_find_kind = string.IsNullOrEmpty(t.targetFindKind) ? 0u : AgesCore.NameId(t.targetFindKind),
                    out_param = (uint)t.outParameter,
                });
            return BlobBytes.Finish(blob);
        }

        static uint Tag(string name) => string.IsNullOrEmpty(name) ? 0u : AgesCore.TagId(name);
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

    /// <summary>The slot data of a smart object definition that sessions need.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Smart Object Slots")]
    public class ObjectSlotsAsset : GameplayAsset
    {
        public List<ObjectSlot> slots = new List<ObjectSlot>();

        protected override unsafe byte[] Cook()
        {
            if (slots.Count > AgesGplayH.AGES_GPLAY_MAX_SESSION_SLOTS)
                throw new InvalidOperationException($"{name}: at most {AgesGplayH.AGES_GPLAY_MAX_SESSION_SLOTS} slots");
            var slotDefs = new List<AgesGplayObjectSlotDef>();
            var links = new List<AgesGplaySlotLinkDef>();
            foreach (var s in slots)
            {
                var d = new AgesGplayObjectSlotDef { link_begin = (uint)links.Count, link_count = (uint)s.links.Count };
                for (int i = 0; i < s.activityTags.Length && i < 7; i++)
                {
                    d.activity_tags.ids[i] = AgesCore.TagId(s.activityTags[i]);
                    d.activity_tags.count = (uint)i + 1;
                }
                slotDefs.Add(d);
                foreach (var l in s.links) links.Add(new AgesGplaySlotLinkDef { tag = AgesCore.TagId(l.tag), slot = (uint)l.slot });
            }
            var blob = new List<byte>();
            BlobBytes.Add(blob, new AgesGplayObjectHeader
            {
                magic = AgesGplayDefsH.AGES_GPLAY_OBJECT_MAGIC,
                version = AgesGplayDefsH.AGES_GPLAY_ASSET_VERSION,
                slot_count = (uint)slotDefs.Count,
                link_count = (uint)links.Count,
            });
            foreach (var s in slotDefs) BlobBytes.Add(blob, s);
            foreach (var l in links) BlobBytes.Add(blob, l);
            return BlobBytes.Finish(blob);
        }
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

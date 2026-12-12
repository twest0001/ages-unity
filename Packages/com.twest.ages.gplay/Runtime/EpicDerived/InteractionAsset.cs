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
    /// <summary>What using a smart object slot does: a behavior or a state machine.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Interaction")]
    [UnityEngine.Icon("Packages/com.twest.ages.gplay/Editor/Icons/AgesGplayAsset.png")]
    public class InteractionAsset : GameplayAsset
    {
        [Tooltip("Run the interaction from a state machine instead of the task list alone.")]
        public bool useStateMachine;
        [Tooltip("Id of the behavior that runs the interaction.")]
        public ulong behaviorId;
        [Tooltip("Id of the state machine that runs the interaction, when a state machine is used.")]
        public ulong stateMachineId;
        [Tooltip("Tasks the interaction runs.")]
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
}

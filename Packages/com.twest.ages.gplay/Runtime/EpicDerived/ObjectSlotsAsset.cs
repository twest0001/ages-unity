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
    /// <summary>The slot data of a smart object definition that sessions need.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Smart Object Slots")]
    [UnityEngine.Icon("Packages/com.twest.ages.gplay/Editor/Icons/AgesGplayAsset.png")]
    public class ObjectSlotsAsset : GameplayAsset
    {
        [Tooltip("Slots an object offers for interactions.")]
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
}

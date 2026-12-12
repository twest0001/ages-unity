// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using Unity.Burst;

namespace Ages.Ability
{
    /// <summary>
    /// The function tables as Burst code reads them. Nothing managed may live here:
    /// Burst compiles this class's static constructor.
    /// </summary>
    public static class AbilitySlots
    {
        struct AbilitySlotKey { }
        struct TagsSlotKey { }

        public static readonly SharedStatic<ApiSlot<AgesAbilityApi>> Api =
            SharedStatic<ApiSlot<AgesAbilityApi>>.GetOrCreate<AbilitySlotKey>();
        public static readonly SharedStatic<ApiSlot<AgesTagsApi>> Tags =
            SharedStatic<ApiSlot<AgesTagsApi>>.GetOrCreate<TagsSlotKey>();
    }

    /// <summary>The two native libraries the ability package drives, and small shared helpers.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class Abilities
    {
        /// <summary>ages_ability: worlds, actors, effects, abilities and cues.</summary>
        public static readonly SystemHandle<AgesAbilityApi> Handle =
            new SystemHandle<AgesAbilityApi>("ability", "com.twest.ages.ability", AgesAbilityH.AGES_ABILITY_API_MAJOR, AbilitySlots.Api);

        /// <summary>ages_tags: the tool library that builds dictionaries, queries and cue routes.</summary>
        public static readonly SystemHandle<AgesTagsApi> TagTools =
            new SystemHandle<AgesTagsApi>("tags", "com.twest.ages", AgesTagsH.AGES_TAGS_API_MAJOR, AbilitySlots.Tags);

        public static void Open()
        {
            Handle.Open();
            TagTools.Open();
        }

        public static ref AgesAbilityApi Api => ref Handle.Api;
        public static void* Context => Handle.Context;

        /// <summary>Collects an ages_writer's output.</summary>
        internal static byte[] Capture(System.Func<System.IntPtr, int> call, string what) => WriterSink.Capture(call, what);
    }
}

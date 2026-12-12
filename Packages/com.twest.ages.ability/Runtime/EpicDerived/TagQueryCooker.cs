// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h (FGameplayTagQuery expression types)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;

namespace Ages.Ability
{
    /// <summary>Compiles a one-expression tag query to an AGTQ blob through the tags tool library.</summary>
    public static unsafe class TagQueryCooker
    {
        public static byte[] Cook(in TagQueryDef q)
        {
            if (q.IsEmpty) return null;
            var ids = q.tags.Ids();
            var expr = new AgesTagqExpr
            {
                type = q.match == TagMatch.Any ? AgesTagsDefsH.AGES_TAGQ_ANY_TAGS_MATCH
                    : q.match == TagMatch.All ? AgesTagsDefsH.AGES_TAGQ_ALL_TAGS_MATCH
                    : AgesTagsDefsH.AGES_TAGQ_NO_TAGS_MATCH,
                first = 0,
                count = (uint)ids.Length,
            };
            Abilities.TagTools.Open();
            fixed (uint* p = ids)
            {
                var ptr = (IntPtr)p;
                var e = expr;
                var ep = (IntPtr)(&e);
                return Abilities.Capture(writer => Abilities.TagTools.Api.query_build(
                    Abilities.TagTools.Context, (void*)ep, 1, (uint*)ptr, (uint)ids.Length, (AgesWriter*)writer), "query_build");
            }
        }
    }
}

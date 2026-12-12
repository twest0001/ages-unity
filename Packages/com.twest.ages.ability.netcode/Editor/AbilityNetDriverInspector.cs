// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.Ability.Netcode.EditorTools
{
    [CustomEditor(typeof(AbilityNetDriver))]
    sealed class AbilityNetDriverInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (((AbilityNetDriver)target).database == null)
                yield return AgesIssue.Warning("Without a database no content is registered; every peer needs the same one", target)
                    .WithAssignOrCreateAsset<Ages.Ability.AbilityDatabase>(target, "database");
        }
    }
}

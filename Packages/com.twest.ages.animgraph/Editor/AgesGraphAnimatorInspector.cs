// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using Object = UnityEngine.Object;

namespace Ages.AnimGraph.EditorTools
{
    /// <summary>The component that plays a cooked animation graph on a skeleton.</summary>
    [CustomEditor(typeof(AgesGraphAnimator)), CanEditMultipleObjects]
    sealed class AgesGraphAnimatorInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var a = (AgesGraphAnimator)target;
            if (a.graph == null)
                yield return AgesIssue.Warning("Assign an animation graph; without one the component does nothing.", a).WithAssignOrCreateAsset<AgesAnimGraph>(a, "graph");
            else if (a.graph.skeleton == null)
                yield return AgesIssue.Error("The graph has no skeleton: open the graph and choose its Skeleton.", a.graph);
            if (a.manualUpdate)
                yield return AgesIssue.Info("Manual update is on: call Evaluate each frame yourself.", a).At("manualUpdate");
        }
    }
}

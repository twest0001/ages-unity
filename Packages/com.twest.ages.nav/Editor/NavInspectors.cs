// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Nav.Editor
{
    [CustomEditor(typeof(NavWorld)), CanEditMultipleObjects]
    sealed class NavWorldInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => NavChecks.World((NavWorld)target);
    }

    [CustomEditor(typeof(NavSurface)), CanEditMultipleObjects]
    sealed class NavSurfaceInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() =>
            {
                foreach (var t in targets) NavBaking.Bake((NavSurface)t);
                Revalidate();
                SceneView.RepaintAll();
            }) { text = "Bake" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => NavChecks.Surface((NavSurface)target);
    }

    [CustomEditor(typeof(NavAgent)), CanEditMultipleObjects]
    sealed class NavAgentInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) => NavChecks.Agent((NavAgent)target);
    }

    // The editor audit (EDITOR-UX rule 4) wants an inspector for every authoring type.
    [CustomEditor(typeof(NavVolume), true), CanEditMultipleObjects]
    sealed class NavVolumeInspector : AgesInspector { }

    [CustomEditor(typeof(NavLink)), CanEditMultipleObjects]
    sealed class NavLinkInspector : AgesInspector { }

    [CustomEditor(typeof(NavInvoker)), CanEditMultipleObjects]
    sealed class NavInvokerInspector : AgesInspector { }

    [CustomEditor(typeof(NavAgentType)), CanEditMultipleObjects]
    sealed class NavAgentTypeInspector : AgesInspector { }

    [CustomEditor(typeof(NavAreaTable)), CanEditMultipleObjects]
    sealed class NavAreaTableInspector : AgesInspector { }

    [CustomEditor(typeof(NavQueryFilter)), CanEditMultipleObjects]
    sealed class NavQueryFilterInspector : AgesInspector { }

    [CustomEditor(typeof(NavAvoidanceProfile)), CanEditMultipleObjects]
    sealed class NavAvoidanceProfileInspector : AgesInspector { }

    [CustomEditor(typeof(NavData)), CanEditMultipleObjects]
    sealed class NavDataInspector : AgesInspector { }
}

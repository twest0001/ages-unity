// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ephem.Editor
{
    [CustomEditor(typeof(AgesEphemWorld))]
    [CanEditMultipleObjects]
    sealed class AgesEphemWorldInspector : AgesInspector
    {
        protected override void BuildHeader(VisualElement header) =>
            header.Add(new Button(() => DayCycleWindow.Open()) { text = "Day Cycle window" });

        protected override IEnumerable<AgesIssue> Validate(Object target) =>
            EphemChecks.World((AgesEphemWorld)target);
    }

    [CustomEditor(typeof(AgesDayModifier))]
    [CanEditMultipleObjects]
    sealed class AgesDayModifierInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target) =>
            EphemChecks.Modifier((AgesDayModifier)target);
    }

    [CustomEditor(typeof(AgesDayProfile))]
    [CanEditMultipleObjects]
    sealed class AgesDayProfileInspector : AgesInspector { }

    [CustomEditor(typeof(AgesSkyDome))]
    sealed class AgesSkyDomeInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var dome = (AgesSkyDome)target;
            if (dome.pointMaterial == null)
                yield return AgesIssue.Warning("No point material: stars and planets are not drawn. Assign a material that uses the AGES point shader to Point Material.", dome);
            if (dome.catalog == null) yield return AgesIssue.Info("No star catalog assigned.", dome);
        }
    }

    [CustomEditor(typeof(AgesStarCatalog))]
    sealed class AgesStarCatalogInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            ((AgesStarCatalog)target).Parse(out string error);
            if (error != null) yield return AgesIssue.Error(error, target);
        }
    }

    [CustomEditor(typeof(AgesDayBinding))]
    [CanEditMultipleObjects]
    sealed class AgesDayBindingInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var b = (AgesDayBinding)target;
            var world = b.world != null ? b.world : AgesEphemWorld.Main;
            if (world == null || world.profile == null) yield break;
            if (!world.profile.channels.Exists(c => c != null && c.name == b.channel))
                yield return AgesIssue.Warning($"The profile has no channel '{b.channel}'.", b).WithFix("Add channel", () =>
                {
                    Undo.RecordObject(world.profile, "Add channel");
                    world.profile.channels.Add(new DayChannel { name = b.channel });
                    world.profile.MarkChanged();
                    EditorUtility.SetDirty(world.profile);
                });
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Move.EditorTools
{
    [CustomEditor(typeof(AgesLayeredMoveAsset))]
    [CanEditMultipleObjects]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed class LayeredMoveEditor : AgesInspector
    {
        static readonly Dictionary<AgesLayeredMoveKind, string[]> s_Fields = new Dictionary<AgesLayeredMoveKind, string[]>
        {
            { AgesLayeredMoveKind.LinearVelocity, new[] { "velocity", "relativeToStartFacing", "alwaysRelative", "magnitudeCurve" } },
            { AgesLayeredMoveKind.JumpImpulse, new[] { "upwardsSpeed" } },
            { AgesLayeredMoveKind.JumpTo, new[] { "jumpDistance", "jumpHeight", "pathOffsetCurve", "timeMappingCurve" } },
            { AgesLayeredMoveKind.MoveTo, new[] { "targetLocation", "restrictSpeedToExpected", "pathOffsetCurve", "timeMappingCurve" } },
            { AgesLayeredMoveKind.RadialImpulse, new[] { "location", "radius", "magnitude", "push", "noVerticalVelocity", "useFixedDirection", "fixedDirection", "distanceFalloffCurve", "magnitudeCurve" } },
            { AgesLayeredMoveKind.Launch, new[] { "launchVelocity", "forceMode" } },
            { AgesLayeredMoveKind.MultiJump, new[] { "maximumInAirJumps", "upwardsSpeed" } },
            { AgesLayeredMoveKind.RootMotion, new[] { "rootMotionScale" } },
        };

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("kind"));
            var kindFields = new AgesSection("This move", "move-layered-kind");
            body.Add(kindFields);
            var timing = new AgesSection("Timing and mixing", "move-layered-timing");
            foreach (var f in new[] { "duration", "mixMode", "priority", "finishVelocity", "finishSetVelocity", "finishClampVelocity", "tag" })
                timing.Add(Field(f));
            body.Add(timing);

            void Rebuild()
            {
                kindFields.Clear();
                var kind = (AgesLayeredMoveKind)serializedObject.FindProperty("kind").intValue;
                if (serializedObject.FindProperty("kind").hasMultipleDifferentValues)
                {
                    kindFields.Add(new Label("Different kinds selected."));
                    return;
                }
                if (s_Fields.TryGetValue(kind, out var names))
                    foreach (var n in names) kindFields.Add(Field(n));
            }
            Rebuild();
            body.TrackPropertyValue(serializedObject.FindProperty("kind"), _ => Rebuild());
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var m = (AgesLayeredMoveAsset)target;
            if (m.duration == 0) yield return AgesIssue.Warning("A duration of 0 ends the move after one tick: set Duration above zero.", m);
            bool needsEnd = m.kind != AgesLayeredMoveKind.MultiJump && m.kind != AgesLayeredMoveKind.RootMotion;
            if (needsEnd && m.duration < 0) yield return AgesIssue.Warning("Without a time limit this move runs until you cancel it by tag.", m);
        }
    }
}

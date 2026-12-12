// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Move.EditorTools
{
    [CustomEditor(typeof(AgesMovementSet))]
    [CanEditMultipleObjects]
    sealed class MovementSetEditor : AgesInspector
    {
        CookStatusView _cook;
        Button _reset;
        double _confirmUntil;

        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("defaultMode"));

            var modes = new AgesSection("Modes", "move-set-modes");
            modes.Add(new ManagedReferenceList(serializedObject.FindProperty("modes"), typeof(AgesModeSettings), "Modes"));
            body.Add(modes);

            var common = new AgesSection("Shared settings", "move-set-common");
            common.Add(Field("common", "Walking, floor and jump"));
            body.Add(common);

            var stance = new AgesSection("Crouch", "move-set-stance", false);
            stance.Add(Field("stance", "Crouch"));
            body.Add(stance);

            var curves = new AgesSection("Curves", "move-set-curves", false);
            curves.Add(Field("curves"));
            body.Add(curves);

            _cook = new CookStatusView(Cook);
            body.Add(_cook);
            _reset = new Button(ResetClicked) { text = "Reset to defaults", tooltip = "Every setting back to the library's defaults. Modes and names are kept." };
            body.Add(_reset);

            body.TrackSerializedObjectValue(serializedObject, _ =>
            {
                foreach (var t in targets) ((AgesMovementSet)t).Invalidate();
                body.schedule.Execute(Cook);
            });
            body.schedule.Execute(Cook);
        }

        void Cook()
        {
            if (_cook == null || target == null) return;
            var set = (AgesMovementSet)target;
            try
            {
                byte[] blob = set.Cook();
                ulong hash = 14695981039346656037UL;
                foreach (byte b in blob) hash = unchecked((hash ^ b) * 1099511628211UL);
                _cook.Set(blob.Length, hash, DateTime.UtcNow, false, null);
                // Characters already using the set pick the change up at their next tick.
                if (EditorApplication.isPlaying && !serializedObject.isEditingMultipleObjects) set.Reapply();
            }
            catch (Exception e)
            {
                _cook.Set(0, 0, null, true, e.Message);
            }
        }

        void ResetClicked()
        {
            if (EditorApplication.timeSinceStartup > _confirmUntil)
            {
                _confirmUntil = EditorApplication.timeSinceStartup + 5;
                _reset.text = "Confirm: reset every setting";
                _reset.schedule.Execute(() => _reset.text = "Reset to defaults").StartingIn(5000);
                return;
            }
            _confirmUntil = 0;
            _reset.text = "Reset to defaults";
            foreach (var t in targets) ResetSet((AgesMovementSet)t);
            serializedObject.Update();
        }

        public static void ResetSet(AgesMovementSet set)
        {
            AgesUndo.Record(set, "Reset Movement Set");
            string ground = set.common.groundMode, air = set.common.airMode;
            set.common = AgesCommonSettings.Defaults();
            set.common.groundMode = ground;
            set.common.airMode = air;
            set.stance = AgesStanceSettings.Defaults();
            foreach (var m in set.modes) m?.ResetToDefaults();
            set.Invalidate();
            AgesUndo.Changed(set);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => ValidateSet((AgesMovementSet)target);

        public static IEnumerable<AgesIssue> ValidateSet(AgesMovementSet set)
        {
            var modes = set.modes.Where(m => m != null).ToList();
            if (modes.Count == 0)
            {
                yield return AgesIssue.Error("A set needs at least one mode.", set).WithFix("Add walking and falling", () =>
                {
                    AgesUndo.Record(set, "Add Modes");
                    set.modes.Add(new AgesWalkingModeSettings());
                    set.modes.Add(new AgesFallingModeSettings());
                    AgesUndo.Changed(set);
                });
                yield break;
            }
            if (modes.Count > AgesMoveH.AGES_MOVE_MAX_MODES) yield return AgesIssue.Error($"At most {AgesMoveH.AGES_MOVE_MAX_MODES} modes per set.", set);
            foreach (var group in modes.GroupBy(m => m.name ?? ""))
            {
                if (group.Key.Length == 0) yield return AgesIssue.Error("Every mode needs a name: type one in each mode of the Modes list.", set).At("modes");
                else if (group.Count() > 1) yield return AgesIssue.Error($"Two modes are named \"{group.Key}\". Names must be unique: rename one of them.", set).At("modes");
            }
            foreach (var (name, field) in new[] { (set.defaultMode, "default mode"), (set.common.groundMode, "ground mode"), (set.common.airMode, "air mode") })
            {
                if (modes.Any(m => m.name == name)) continue;
                var issue = AgesIssue.Error($"The {field} \"{name}\" is not a mode of this set.", set);
                if (field == "air mode" && !modes.Any(m => m is AgesFallingModeSettings))
                    issue.WithFix("Add falling", () =>
                    {
                        AgesUndo.Record(set, "Add Falling Mode");
                        set.modes.Add(new AgesFallingModeSettings { name = name });
                        AgesUndo.Changed(set);
                    });
                yield return issue;
            }
            if (set.common.maxStepHeight > set.stance.crouchHalfHeight * 2f)
                yield return AgesIssue.Warning("Max step height is taller than the crouched capsule: lower Max Step Height or raise the crouch half height.", set);
            foreach (var group in set.curves.GroupBy(c => c.name ?? "").Where(g => g.Count() > 1 || g.Key.Length == 0))
                yield return AgesIssue.Error(group.Key.Length == 0 ? "Every curve needs a name: type one in each curve of the Curves list." : $"Two curves are named \"{group.Key}\": rename one of them.", set);
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>Fall, stumble and get-up settings, with buttons to try them in Play mode.</summary>
    [CustomEditor(typeof(AgesCharacterRagdoll)), CanEditMultipleObjects]
    public sealed class AgesCharacterRagdollInspector : AgesInspector
    {
        StatusChip _chip;

        protected override void BuildHeader(VisualElement header)
        {
            _chip = new StatusChip(AgesStatus.Off, "Edit mode");
            header.Add(_chip);
            header.schedule.Execute(UpdateChip).Every(200);
        }

        void UpdateChip()
        {
            if (target == null || _chip == null) return;
            var r = (AgesCharacterRagdoll)target;
            if (!Application.isPlaying) { _chip.Set(AgesStatus.Off, "Edit mode"); return; }
            _chip.Set(r.State == RagdollState.Animated ? AgesStatus.Ok : r.State == RagdollState.GettingUp ? AgesStatus.Busy : AgesStatus.Warn,
                      r.State.ToString());
        }

        protected override void BuildBody(VisualElement body)
        {
            var test = new AgesSection("Try it (Play mode)", "ages.charsetup.ragdoll.try");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            row.Add(Act("Fall", r => r.Fall(r.transform.forward * -40f + Vector3.up * 20f)));
            row.Add(Act("Stumble", r => r.Stumble(r.transform.forward * -(r.stumbleImpulse * 1.5f), r.Hips != null ? r.Hips.worldCenterOfMass + Vector3.up * 0.3f : r.transform.position)));
            row.Add(Act("Get up", r => r.GetUp()));
            row.Add(Act("Push", r => r.Push(r.transform.forward * -(r.knockdownImpulse * 0.7f), r.Hips != null ? r.Hips.worldCenterOfMass : r.transform.position)));
            test.Add(row);
            row.SetEnabled(Application.isPlaying);
            body.Add(test);

            var bodyS = new AgesSection("Body", "ages.charsetup.ragdoll.body", open: false);
            foreach (string f in new[] { "animator", "bodies", "disableBehaviours", "disableColliders" }) bodyS.Add(Field(f));
            body.Add(bodyS);
            var falling = new AgesSection("Falling", "ages.charsetup.ragdoll.falling");
            foreach (string f in new[] { "knockdownImpulse", "stumbleImpulse", "fallHeightRatio", "fallTilt" }) falling.Add(Field(f));
            body.Add(falling);
            var active = new AgesSection("Active ragdoll", "ages.charsetup.ragdoll.active");
            foreach (string f in new[] { "muscleStrength", "muscleDamping", "stumbleCurve", "stumbleTime", "balance" }) active.Add(Field(f));
            body.Add(active);
            var up = new AgesSection("Getting up", "ages.charsetup.ragdoll.up");
            foreach (string f in new[] { "autoGetUp", "restSpeed", "restTime", "minRagdollTime", "maxRagdollTime", "getUpBlendTime", "getUpFromBackState", "getUpFromFrontState", "groundMask" }) up.Add(Field(f));
            body.Add(up);
            var events = new AgesSection("Events", "ages.charsetup.ragdoll.events", open: false);
            foreach (string f in new[] { "onFall", "onStumble", "onGetUp", "onStanding" }) events.Add(Field(f));
            body.Add(events);
        }

        Button Act(string label, System.Action<AgesCharacterRagdoll> action) =>
            new Button(() => { foreach (var t in targets) if (t is AgesCharacterRagdoll r) action(r); }) { text = label };

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var r = (AgesCharacterRagdoll)target;
            if (r.bodies.Count < 10 || r.bodies[0].body == null)
                yield return AgesIssue.Error("No ragdoll bodies. Run the one-click setup to build them from the bones.", r).At("bodies")
                    .WithFix("Set up character", () => CharacterEditorUtil.SetUp(r.gameObject));
            if (r.animator == null)
                yield return AgesIssue.Warning("No Animator: the character cannot blend back to an animation.", r).At("animator")
                    .WithFix("Find Animator", () => AgesUndo.Modify(r, "Find animator", () => r.animator = r.GetComponentInChildren<Animator>(true)));
            else if (r.animator.runtimeAnimatorController == null)
                yield return AgesIssue.Info("The Animator has no controller; there is no animation to blend to.", r);
            if (r.bodies.Count >= 10 && r.transform.lossyScale != Vector3.one && Mathf.Abs(r.transform.lossyScale.x - 1f) > 0.01f)
                yield return AgesIssue.Info("The character is scaled. Masses and limits stay as built; rebuild the ragdoll after changing the scale.", r);
        }
    }

    /// <summary>Wind settings of a character, with the wind it feels right now.</summary>
    [CustomEditor(typeof(RagdollWind)), CanEditMultipleObjects]
    public sealed class RagdollWindInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var live = new Label { name = "live" };
            live.AddToClassList("ages-muted");
            body.Add(live);
            body.schedule.Execute(() =>
            {
                if (target == null) return;
                var w = (RagdollWind)target;
                live.text = Application.isPlaying ? $"Wind on the character: {w.CurrentWind.magnitude:0.0} m/s" : "Wind on the character is shown in Play mode.";
            }).Every(250);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var w = (RagdollWind)target;
            if (w.ragdoll == null && w.GetComponent<AgesCharacterRagdoll>() == null)
                yield return AgesIssue.Error("No Character Ragdoll on this object: wind has nothing to push.", w).At("ragdoll")
                    .WithFix("Set up character", () => CharacterEditorUtil.SetUp(w.gameObject));
            if (w.knockdownSpeed < w.stumbleSpeed)
                yield return AgesIssue.Warning("Knockdown speed is below stumble speed: characters never stumble.", w).At("knockdownSpeed")
                    .WithFix("Raise knockdown speed", () => AgesUndo.Modify(w, "Raise knockdown speed", () => w.knockdownSpeed = w.stumbleSpeed + 8f));
            if (Ages.Wind.WindWorld.Main == null && !Application.isPlaying)
                yield return AgesIssue.Info("No AGES wind world in the scene. Set CharacterWind.Uniform from script, or add a Wind World to read the system's wind.", w);
        }
    }

    /// <summary>Puts an outfit on a character and takes it off.</summary>
    [CustomEditor(typeof(OutfitSwapper)), CanEditMultipleObjects]
    public sealed class OutfitSwapperInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("outfit"));
            body.Add(Field("applyOnStart"));
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => Each(s => { Undo.RegisterFullObjectHierarchyUndo(s.gameObject, "Apply outfit"); s.Apply(); })) { text = "Apply" });
            row.Add(new Button(() => Each(s => { Undo.RegisterFullObjectHierarchyUndo(s.gameObject, "Remove outfit"); s.Revert(); })) { text = "Remove" });
            row.Add(new Button(() => Each(s =>
            {
                Undo.RecordObject(s, "Hi-vis outfit");
                s.outfit = CharacterEditorUtil.HiVisOutfit();
                serializedObject.Update();
            })) { text = "Use hi-vis crew outfit" });
            body.Add(row);
        }

        void Each(System.Action<OutfitSwapper> action)
        {
            foreach (var t in targets) if (t is OutfitSwapper s) { action(s); EditorUtility.SetDirty(s); }
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (OutfitSwapper)target;
            if (s.outfit == null)
                yield return AgesIssue.Info("No outfit assigned.", s).At("outfit")
                    .WithFix("Use hi-vis crew outfit", () => AgesUndo.Modify(s, "Hi-vis outfit", () => s.outfit = CharacterEditorUtil.HiVisOutfit()));
            else if (s.outfit.swaps.Count == 0 && s.outfit.attachments.Count == 0)
                yield return AgesIssue.Warning("The outfit has no material swaps and no gear.", s.outfit);
        }
    }

    /// <summary>Material swaps and gear of an outfit.</summary>
    [CustomEditor(typeof(CharacterOutfit)), CanEditMultipleObjects]
    public sealed class CharacterOutfitInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var swaps = new AgesSection("Material swaps", "ages.charsetup.outfit.swaps");
            swaps.Add(new Label("Each swap replaces every material slot whose name contains one of the words.") { name = "swaps-hint" });
            swaps[0].AddToClassList("ages-muted");
            swaps.Add(Field("swaps"));
            body.Add(swaps);
            var gear = new AgesSection("Gear", "ages.charsetup.outfit.gear");
            gear.Add(Field("attachments"));
            body.Add(gear);
            body.Add(new Button(() =>
            {
                var o = (CharacterOutfit)target;
                Undo.RecordObject(o, "Fill with hi-vis");
                OutfitPresets.FillHiVis(o, (n, c, e, s) => CharacterEditorUtil.SaveMaterial(n, c, e, s));
                EditorUtility.SetDirty(o);
                serializedObject.Update();
            }) { text = "Fill with hi-vis vest and hard hat" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var o = (CharacterOutfit)target;
            for (int i = 0; i < o.swaps.Count; i++)
                if (o.swaps[i] != null && o.swaps[i].material == null)
                    yield return AgesIssue.Warning($"Swap {i + 1} has no material.", o).At("swaps");
            for (int i = 0; i < o.attachments.Count; i++)
            {
                var a = o.attachments[i];
                if (a != null && a.part == OutfitPart.None && a.prefab == null)
                    yield return AgesIssue.Warning($"Gear {i + 1} ({a.label}) has neither a built-in part nor a prefab.", o).At("attachments");
                else if (a != null && a.part != OutfitPart.None && a.material == null)
                    yield return AgesIssue.Info($"Gear {i + 1} ({a.label}) has no material: it uses the default gray.", o).At("attachments");
            }
        }
    }
}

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

namespace Ages.Ability.EditorTools
{
    /// <summary>Cook status, live validation and sections shared by the asset inspectors.</summary>
    abstract class AbilityAssetInspector : AgesInspector
    {
        CookStatusView _cook;
        double _checked = -1;

        protected AbilityAsset Asset => (AbilityAsset)target;

        protected override void BuildBody(VisualElement body)
        {
            _cook = new CookStatusView(() =>
            {
                foreach (var t in targets) TryCook((AbilityAsset)t);
                Revalidate();
            });
            body.Add(_cook);
            BuildFields(body);
        }

        protected abstract void BuildFields(VisualElement body);

        static void TryCook(AbilityAsset asset)
        {
            // The reason is stored on the asset and shown in the cook row.
            try { asset.Cook(); }
            catch (Exception e) { Debug.LogWarning($"{asset.name}: {e.Message}", asset); }
        }

        protected sealed override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (AbilityAsset)target;
            // One link for all selected objects of one change.
            if (EditorApplication.timeSinceStartup - _checked > 0.05) AbilityProject.Invalidate();
            var linked = AbilityProject.IssuesOf(asset).ToList();
            _checked = EditorApplication.timeSinceStartup;
            if (_cook != null && target == this.target)
            {
                var blob = asset.StoredBlob;
                _cook.Set(blob?.Length ?? 0, blob == null ? 0 : AssetIds.XxHash64(blob), asset.CookedUtc, false, asset.CookError);
            }
            return Checks(asset).Concat(UnknownTags(asset)).Concat(linked);
        }

        /// <summary>Checks with one-click fixes, beyond what the library reports.</summary>
        protected virtual IEnumerable<AgesIssue> Checks(AbilityAsset asset) => Enumerable.Empty<AgesIssue>();

        static IEnumerable<AgesIssue> UnknownTags(AbilityAsset asset)
        {
            var known = new HashSet<string>(AgesTagSources.All().Select(t => t.Name), StringComparer.OrdinalIgnoreCase);
            var used = new SortedSet<string>(StringComparer.Ordinal);
            var it = new SerializedObject(asset).GetIterator();
            while (it.Next(true))
            {
                if (it.type != "TagContainer") continue;
                var list = it.FindPropertyRelative("tags");
                for (int i = 0; list != null && i < list.arraySize; i++)
                    used.Add(list.GetArrayElementAtIndex(i).stringValue);
            }
            foreach (var tag in used)
            {
                if (string.IsNullOrEmpty(tag) || known.Contains(tag)) continue;
                var issue = AgesIssue.Warning($"'{tag}' is not in a tag registry", asset);
                if (AgesTagSources.CanAdd) issue.WithFix("Add to registry", () => { AgesTagSources.Add(tag); AbilityProject.Invalidate(); });
                yield return issue;
            }
        }

        protected VisualElement Section(VisualElement parent, string title, bool open, params string[] fields)
        {
            var section = new AgesSection(title, $"ages.ability.{target.GetType().Name}.{title}", open);
            foreach (var f in fields) section.Add(Field(f));
            parent.Add(section);
            return section;
        }

        /// <summary>Shows <paramref name="element"/> only while the condition on a field holds.</summary>
        protected void ShowWhen(VisualElement element, string field, Func<SerializedProperty, bool> shown)
        {
            var property = serializedObject.FindProperty(field);
            DrawerUtil.Show(element, shown(property));
            element.parent.TrackPropertyValue(property, p => DrawerUtil.Show(element, shown(p)));
        }
    }

    [CustomEditor(typeof(EffectDefinition))]
    [CanEditMultipleObjects]
    sealed class EffectDefinitionInspector : AbilityAssetInspector
    {
        protected override void BuildHeader(VisualElement header)
        {
            var simulate = new Button(() => EffectSimulatorWindow.Open((EffectDefinition)target)) { text = "Try in Effect Simulator" };
            header.Add(simulate);
        }

        protected override void BuildFields(VisualElement body)
        {
            var duration = Section(body, "Duration", true, "duration");
            var timed = new VisualElement();
            timed.Add(Field("durationSeconds", "Seconds"));
            timed.Add(Field("clampDuration"));
            timed.Add(Field("maxDurationSeconds"));
            duration.Add(timed);
            ShowWhen(timed, "duration", p => p.intValue == (int)DurationPolicy.HasDuration);
            var periodic = new VisualElement();
            foreach (var f in new[] { "period", "executeOnApply", "periodWhenUninhibited" }) periodic.Add(Field(f));
            duration.Add(periodic);
            ShowWhen(periodic, "duration", p => p.intValue != (int)DurationPolicy.Instant);

            var stacking = Section(body, "Stacking", false, "stacking");
            var stack = new VisualElement();
            foreach (var f in new[] { "stackLimit", "stackDuration", "stackPeriod", "stackExpiration", "factorInStackCount",
                                      "denyOverflow", "clearStackOnOverflow", "overflowEffects" })
                stack.Add(Field(f));
            stacking.Add(stack);
            ShowWhen(stack, "stacking", p => p.intValue != 0);

            Section(body, "Modifiers", true, "modifiers");
            Section(body, "Tags this effect gives", true, "grantedTags", "assetTags");
            Section(body, "Blocks abilities with", false, "blockedAbilityTags", "cancelAbilitiesWithTags",
                    "cancelAbilitiesWithoutTags", "cancelMode");
            Section(body, "Applied only if target has", false, "applicationTags", "ongoingTags");
            Section(body, "Removed when", false, "removalTags");
            Section(body, "Cues", true, "cues", "cuesNeedModifierSuccess", "noStackingCues");
            Section(body, "Executions", false, "executions");
            Section(body, "Immunity and removal", false, "immunity", "removeOther");
            Section(body, "Additional effects", false, "chanceToApply", "canApply", "onApplication", "onCompleteAlways",
                    "onCompleteExpired", "onCompleteRemoved", "copyDataToConditionalEffects");
            Section(body, "Granted abilities", false, "grantedAbilities");
        }

        protected override IEnumerable<AgesIssue> Checks(AbilityAsset asset)
        {
            var effect = (EffectDefinition)asset;
            var schemas = AbilityProject.Find<AttributeSchema>();
            var names = new HashSet<string>(schemas.SelectMany(s => s.attributes).Select(a => a.name), StringComparer.Ordinal);
            foreach (var m in effect.modifiers.Select(m => m.attribute).Distinct())
            {
                if (string.IsNullOrEmpty(m)) yield return AgesIssue.Error("A modifier names no attribute: pick one in Modifiers or remove the modifier", effect).At("modifiers");
                else if (!names.Contains(m))
                {
                    var issue = AgesIssue.Warning($"No attribute schema has '{m}'", effect).At("modifiers");
                    if (schemas.Count > 0)
                        issue.WithFix($"Add to {schemas[0].name}", () => AgesUndo.Modify(schemas[0], "Add attribute", () =>
                            schemas[0].attributes.Add(new AttributeSchema.Attribute { name = m })));
                    yield return issue;
                }
            }
            if (effect.stacking != StackingType.None && effect.stackLimit <= 0 && effect.denyOverflow)
                yield return AgesIssue.Warning("Deny overflow does nothing without a stack limit", effect).WithFix("Set limit 1",
                    () => AgesUndo.Modify(effect, "Set stack limit", () => effect.stackLimit = 1));
            if (effect.duration != DurationPolicy.HasDuration && effect.clampDuration)
                yield return AgesIssue.Warning("A maximum duration only applies to effects with a duration", effect).WithFix("Clear max",
                    () => AgesUndo.Modify(effect, "Clear maximum duration", () => effect.clampDuration = false));
            foreach (var cue in effect.cues)
                foreach (var tag in cue.tags.tags)
                {
                    if (string.IsNullOrEmpty(tag) || tag == "Cue" || tag.StartsWith("Cue.", StringComparison.Ordinal)) continue;
                    var bad = tag;
                    yield return AgesIssue.Error($"Cue tag '{bad}' must be under 'Cue.'", effect).WithFix("Move under Cue",
                        () => AgesUndo.Modify(effect, "Move cue tag", () => cue.tags.tags[cue.tags.tags.IndexOf(bad)] = "Cue." + bad));
                }
        }
    }

    [CustomEditor(typeof(AbilityDefinition))]
    [CanEditMultipleObjects]
    sealed class AbilityDefinitionInspector : AbilityAssetInspector
    {
        protected override void BuildFields(VisualElement body)
        {
            var activation = Section(body, "Activation", true, "autoCommit", "autoEnd");
            var delay = Field("autoEndDelay", "End after seconds");
            activation.Add(delay);
            ShowWhen(delay, "autoEnd", p => p.boolValue);
            foreach (var f in new[] { "retrigger", "activateOnGranted", "instancing" }) activation.Add(Field(f));

            Section(body, "Cost and cooldown", true, "cost", "cooldown");

            var script = Section(body, "Script", true);
            script.Add(new BehaviourPicker(serializedObject.FindProperty("behaviour")));

            Section(body, "Tags", true, "abilityTags", "ownedTags", "requiredTags", "blockedTags",
                    "cancelAbilitiesWithTags", "blockAbilitiesWithTags");
            Section(body, "Source and target tags", false, "sourceRequiredTags", "sourceBlockedTags",
                    "targetRequiredTags", "targetBlockedTags");
            Section(body, "Triggers", false, "triggers");
            Section(body, "Effects on activate", false, "onActivate");
            Section(body, "Networking", false, "netExecution", "netSecurity", "replicated", "serverRespectsRemoteCancel");
        }

        protected override IEnumerable<AgesIssue> Checks(AbilityAsset asset)
        {
            var ability = (AbilityDefinition)asset;
            if (ability.cost != null && ability.cost.duration != DurationPolicy.Instant)
                yield return AgesIssue.Error("A cost effect must be instant", ability).WithFix("Open cost effect",
                    () => Selection.activeObject = ability.cost);
            if (ability.cooldown != null && (ability.cooldown.duration != DurationPolicy.HasDuration || ability.cooldown.grantedTags.Count == 0))
                yield return AgesIssue.Error("A cooldown effect needs a duration and a granted tag", ability).WithFix("Open cooldown effect",
                    () => Selection.activeObject = ability.cooldown);
        }
    }

    [CustomEditor(typeof(AttributeSchema))]
    sealed class AttributeSchemaInspector : AbilityAssetInspector
    {
        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("attributes"));
            body.Add(Field("metaRules"));
            var import = new Button(() => Importers.AttributeInitCsv((AttributeSchema)target)) { text = "Import initial values (CSV)…" };
            body.Add(import);
        }
    }

    [CustomEditor(typeof(CurveTable))]
    sealed class CurveTableInspector : AbilityAssetInspector
    {
        protected override void BuildFields(VisualElement body)
        {
            var plot = new PlotView();
            body.Add(plot);
            body.Add(Field("rows"));
            body.Add(new Button(() => Importers.CurveTable((CurveTable)target)) { text = "Import rows (CSV or JSON)…" });

            var table = (CurveTable)target;
            int built = -1;
            void Draw()
            {
                if (built != table.rows.Count)
                {
                    // A plot's series are fixed once added; start over when rows change.
                    var fresh = new PlotView();
                    var parent = plot.parent;
                    int at = parent.IndexOf(plot);
                    plot.RemoveFromHierarchy();
                    parent.Insert(at, plot = fresh);
                    foreach (var r in table.rows) plot.AddSeries(r.name ?? "", 64);
                    built = table.rows.Count;
                }
                float end = table.rows.Where(r => r.curve != null && r.curve.length > 0)
                    .Select(r => r.curve.keys[r.curve.length - 1].time).DefaultIfEmpty(1).Max();
                for (int i = 0; i < table.rows.Count; i++)
                {
                    var curve = table.rows[i].curve;
                    plot.SetValues(i, Enumerable.Range(0, 64).Select(x => curve == null ? 0 : curve.Evaluate(end * x / 63f)).ToArray());
                }
            }
            body.schedule.Execute(Draw).StartingIn(0);
            body.TrackSerializedObjectValue(serializedObject, _ => Draw());
        }
    }

    [CustomEditor(typeof(CalcFormula))]
    sealed class CalcFormulaInspector : AbilityAssetInspector
    {
        protected override void BuildHeader(VisualElement header) =>
            header.Add(new Button(() => FormulaEditorWindow.Open((CalcFormula)target)) { text = "Open Formula Editor" });

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("purpose"));
            body.Add(new FormulaView(serializedObject));
            body.Add(Field("curves"));
            body.Add(Field("nativeName"));
        }
    }
}

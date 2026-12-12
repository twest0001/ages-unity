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
    [CustomEditor(typeof(CueLibrary))]
    sealed class CueLibraryInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var library = (CueLibrary)target;
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < library.handlers.Count; i++)
            {
                var entry = library.handlers[i];
                if (string.IsNullOrEmpty(entry.tag)) yield return AgesIssue.Error($"Entry {i} has no tag: type a Cue tag in it or remove the entry", library)
                    .WithFix("Remove entries without a tag", () => AgesUndo.Modify(library, "Remove entries without a tag",
                        () => library.handlers.RemoveAll(h => string.IsNullOrEmpty(h.tag))));
                else if (!seen.Add(entry.tag)) yield return AgesIssue.Error($"'{entry.tag}' is listed twice: only the first entry is used", library)
                    .WithFix("Remove duplicate entries", () => AgesUndo.Modify(library, "Remove duplicate entries", () =>
                    {
                        var once = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                        library.handlers.RemoveAll(h => !string.IsNullOrEmpty(h.tag) && !once.Add(h.tag));
                    }));
                else if (entry.tag != "Cue" && !entry.tag.StartsWith("Cue.", StringComparison.Ordinal))
                {
                    int at = i;
                    yield return AgesIssue.Error($"Cue tag '{entry.tag}' must be under 'Cue.'", library).WithFix("Move under Cue",
                        () => AgesUndo.Modify(library, "Move cue tag", () =>
                        {
                            var moved = library.handlers[at];
                            moved.tag = "Cue." + moved.tag;
                            library.handlers[at] = moved;
                        }));
                }
                if (entry.handler == null) yield return AgesIssue.Warning($"'{entry.tag}' has no handler prefab: assign one in that entry or remove the entry", library);
            }
        }
    }

    [CustomEditor(typeof(AbilityDatabase))]
    sealed class AbilityDatabaseInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() =>
            {
                var database = (AbilityDatabase)target;
                AgesUndo.Modify(database, "Collect ability assets", () =>
                {
                    database.assets = AbilityProject.Assets()
                        .Where(a => a is AbilityDefinition || a is AttributeSchema || a is EffectDefinition).ToList();
                    if (database.tags == null) database.tags = AbilityProject.Registries().FirstOrDefault();
                    if (database.cues == null) database.cues = AbilityProject.CueLibraries().FirstOrDefault();
                });
                serializedObject.Update();
            }) { text = "Collect every asset in the project", tooltip = "Fills the list with all schemas, abilities and effects." });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var database = (AbilityDatabase)target;
            if (database.assets.Any(a => a == null)) yield return AgesIssue.Error("The list has an empty entry: assign an asset in it or remove it", database)
                .WithFix("Remove empty entries", () => AgesUndo.Modify(database, "Remove empty entries", () => database.assets.RemoveAll(a => a == null)));
            if (database.tags == null) yield return AgesIssue.Warning("No tag registry: tags have no names and parents are unchecked", database)
                .WithFix("Create tag registry", () => AgesFixes.Assign(database, "tags", AgesFixes.CreateAsset<TagRegistry>("Ability")));
            foreach (var p in AbilityProject.Link(AssetStore.Closure(database.assets), database.tags, database.cues))
            {
                var context = p.Asset != null ? (Object)p.Asset : database;
                string text = p.Asset != null ? $"{p.Asset.name}: {p.Message}" : p.Message;
                yield return p.Error ? AgesIssue.Error(text, context) : AgesIssue.Warning(text, context);
            }
        }
    }

    [CustomEditor(typeof(AbilityActor))]
    sealed class AbilityActorInspector : AgesInspector
    {
#if AGES_INPUTSYSTEM
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var map = new ObjectField("Bind actions from") { objectType = typeof(UnityEngine.InputSystem.InputActionAsset) };
            map.tooltip = "Gives each ability whose name contains an action's name that action and an input id.";
            map.RegisterValueChangedCallback(e =>
            {
                if (e.newValue != null) BindActions((AbilityActor)target, (UnityEngine.InputSystem.InputActionAsset)e.newValue);
                serializedObject.Update();
            });
            body.Add(map);
        }

        internal static int BindActions(AbilityActor actor, UnityEngine.InputSystem.InputActionAsset asset)
        {
            var references = AssetDatabase.LoadAllAssetsAtPath(AssetDatabase.GetAssetPath(asset))
                .OfType<UnityEngine.InputSystem.InputActionReference>().Where(r => r.action != null).ToList();
            int bound = 0;
            AgesUndo.Modify(actor, "Bind input actions", () =>
            {
                for (int i = 0; i < actor.abilities.Count; i++)
                {
                    var entry = actor.abilities[i];
                    if (entry.ability == null) continue;
                    var match = references.FirstOrDefault(r =>
                        entry.ability.name.IndexOf(r.action.name, StringComparison.OrdinalIgnoreCase) >= 0);
                    if (match == null) continue;
                    entry.input = match;
                    if (entry.inputId < 0) entry.inputId = i + 1;
                    bound++;
                }
            });
            Debug.Log($"{actor.name}: bound {bound} of {actor.abilities.Count} abilities to actions of {asset.name}", actor);
            return bound;
        }
#endif

        protected override void BuildHeader(VisualElement header)
        {
            header.Add(new Button(() => AbilityDebuggerWindow.Open((AbilityActor)target)) { text = "Debugger" });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var actor = (AbilityActor)target;
            if (actor.schema == null) yield return AgesIssue.Error("No attribute schema: assign one, so the actor knows its attributes", actor)
                    .At("schema").WithFix("Create attribute schema", () => AgesFixes.Assign(actor, "schema", AgesFixes.CreateAsset<AttributeSchema>("Ability")));
            if (actor.host == null && Object.FindAnyObjectByType<AbilityWorldHost>() == null && actor.gameObject.scene.IsValid())
                yield return AgesIssue.Error("The scene has no Ability World", actor)
                    .WithFix("Create one", () => SceneMenus.CreateWorld(null));
            var ids = actor.abilities.Where(a => a.inputId >= 0).GroupBy(a => a.inputId).Where(g => g.Count() > 1);
            foreach (var g in ids)
                yield return AgesIssue.Warning($"{g.Count()} abilities share input id {g.Key}; one press activates all. Give each ability its own Input Id", actor).At("abilities");
        }
    }

    [CustomEditor(typeof(AbilityWorldHost))]
    sealed class AbilityWorldHostInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            if (((AbilityWorldHost)target).database == null)
                yield return AgesIssue.Info("Without a database, assets register when actors first use them", target)
                    .WithAssignOrCreateAsset<AbilityDatabase>(target, "database");
        }
    }

    [CustomEditor(typeof(AbilityAnimationEvents))]
    sealed class AbilityAnimationEventsInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() => Importers.ScanClips(((AbilityAnimationEvents)target).gameObject))
                { text = "Check this animator's clip events" });
        }
    }

    [CustomEditor(typeof(CueHandler), true)]
    [CanEditMultipleObjects]
    sealed class CueHandlerInspector : AgesInspector { }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    public enum AgesSeverity { Info, Warning, Error }

    /// <summary>One validation result. docs/EDITOR-UX.md section 8.</summary>
    public sealed class AgesIssue
    {
        public AgesSeverity Severity;
        /// <summary>What is wrong and what to do about it, in one or two plain sentences.</summary>
        public string Message;
        /// <summary>Pinged and selected when the issue is clicked.</summary>
        public Object Context;
        /// <summary>Optional property path the issue is on (for inline display).</summary>
        public string PropertyPath;
        public string FixLabel;
        public Action Fix;

        public static AgesIssue Error(string message, Object context = null) =>
            new AgesIssue { Severity = AgesSeverity.Error, Message = message, Context = context };
        public static AgesIssue Warning(string message, Object context = null) =>
            new AgesIssue { Severity = AgesSeverity.Warning, Message = message, Context = context };
        public static AgesIssue Info(string message, Object context = null) =>
            new AgesIssue { Severity = AgesSeverity.Info, Message = message, Context = context };

        /// <summary>Adds a one-click fix. Fixes should record Undo (AgesUndo).</summary>
        public AgesIssue WithFix(string label, Action fix)
        {
            FixLabel = label;
            Fix = fix;
            return this;
        }

        /// <summary>Fix: create the default asset of the field's type under Assets/AGES/&lt;System&gt;/ and assign it.</summary>
        public AgesIssue WithCreateDefault(Object owner, string propertyPath, string label = null)
        {
            var type = AgesFixes.FieldType(owner, propertyPath);
            if (type == null) return this;
            PropertyPath = propertyPath;
            return WithFix(label ?? "Create default " + ObjectNames.NicifyVariableName(type.Name),
                           () => AgesFixes.CreateDefaultAndAssign(owner, propertyPath));
        }

        /// <summary>Fix: add component T to a GameObject.</summary>
        public AgesIssue WithAddComponent<T>(GameObject go, string label = null) where T : Component =>
            go == null ? this : WithFix(label ?? "Add " + ObjectNames.NicifyVariableName(typeof(T).Name), () => AgesFixes.AddComponent<T>(go));

        /// <summary>Fix: assign the T found in the open scenes (only when one is there) to a field.</summary>
        public AgesIssue WithAssignFromScene<T>(Object owner, string propertyPath, string label = null) where T : Object
        {
            var found = AgesFixes.FindInScene<T>();
            if (found == null) return this;
            PropertyPath = propertyPath;
            return WithFix(label ?? $"Use '{found.name}'", () => AgesFixes.Assign(owner, propertyPath, found));
        }

        /// <summary>
        /// Fix for an empty reference to a scene component: use the one in the open scenes, or create a GameObject
        /// with it and use that.
        /// </summary>
        public AgesIssue WithAssignOrCreateInScene<T>(Object owner, string propertyPath, string label = null) where T : Component
        {
            PropertyPath = propertyPath;
            var found = AgesFixes.FindInScene<T>();
            string nice = ObjectNames.NicifyVariableName(typeof(T).Name);
            if (found != null) return WithFix(label ?? $"Use '{found.name}'", () => AgesFixes.Assign(owner, propertyPath, found));
            return WithFix(label ?? "Create " + nice, () => AgesFixes.Assign(owner, propertyPath, AgesFixes.CreateObject<T>(nice)));
        }

        /// <summary>
        /// Fix for an empty reference to an asset: use the only one of that type in the project, else create the default
        /// (types marked [AgesDefaultAsset]). No fix when neither is possible.
        /// </summary>
        public AgesIssue WithAssignOrCreateAsset<T>(Object owner, string propertyPath, string label = null) where T : ScriptableObject
        {
            var guids = AssetDatabase.FindAssets("t:" + typeof(T).Name);
            if (guids.Length == 1)
            {
                var only = AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(guids[0]));
                if (only != null)
                {
                    PropertyPath = propertyPath;
                    return WithFix($"Use '{only.name}'", () => AgesFixes.Assign(owner, propertyPath, only));
                }
            }
            return WithCreateDefault(owner, propertyPath, label);
        }

        public AgesIssue At(string propertyPath)
        {
            PropertyPath = propertyPath;
            return this;
        }

        internal static string IconName(AgesSeverity s) =>
            s == AgesSeverity.Error ? "console.erroricon.sml" : s == AgesSeverity.Warning ? "console.warnicon.sml" : "console.infoicon.sml";
    }

    /// <summary>
    /// Validation results with severity icons, click-to-ping and fix buttons. Hidden when empty.
    /// A fix runs inside one Undo group; "Fix all" appears when two or more errors or warnings have a fix.
    /// </summary>
    public sealed class IssueList : VisualElement
    {
        readonly Foldout _fold = new Foldout { value = true };
        readonly List<AgesIssue> _issues = new List<AgesIssue>();

        /// <summary>Raised after fixes ran, so the owner can re-validate.</summary>
        public event Action Fixed;

        public IReadOnlyList<AgesIssue> Issues => _issues;

        /// <summary>Errors and warnings that have a fix (what "Fix all" runs).</summary>
        public IEnumerable<AgesIssue> Fixable => _issues.Where(i => i.Fix != null && i.Severity != AgesSeverity.Info);

        public IssueList()
        {
            AddToClassList("ages-issues");
            Add(_fold);
            Set(Array.Empty<AgesIssue>());
        }

        /// <summary>Runs one issue's fix in one Undo group. Returns false when there is none or it threw.</summary>
        public static bool RunFix(AgesIssue issue)
        {
            if (issue?.Fix == null) return false;
            using (AgesUndo.Group("Fix: " + (issue.FixLabel ?? "issue")))
            {
                try { issue.Fix(); }
                catch (Exception e)
                {
                    Debug.LogError($"[ages:editor] A fix failed: {e.Message}\n{e.StackTrace}");
                    return false;
                }
            }
            return true;
        }

        /// <summary>Runs the given fixes in one Undo group; returns how many ran without throwing.</summary>
        public static int RunFixes(IEnumerable<AgesIssue> issues)
        {
            int ran = 0;
            using (AgesUndo.Group("Fix all"))
            {
                foreach (var issue in issues.ToList())
                {
                    if (issue?.Fix == null) continue;
                    try { issue.Fix(); ran++; }
                    catch (Exception e) { Debug.LogError($"[ages:editor] A fix failed: {e.Message}\n{e.StackTrace}"); }
                }
            }
            return ran;
        }

        /// <summary>Runs the fix with this button label, then raises Fixed. For screenshots and tests.</summary>
        public bool RunFixByLabel(string label)
        {
            var issue = _issues.FirstOrDefault(i => i.Fix != null && i.FixLabel == label);
            if (issue == null) return false;
            bool ok = RunFix(issue);
            Fixed?.Invoke();
            return ok;
        }

        /// <summary>The "Fix all" button's action; also used by tests.</summary>
        public int FixAll()
        {
            int ran = RunFixes(Fixable);
            Fixed?.Invoke();
            return ran;
        }

        public void Set(IEnumerable<AgesIssue> issues)
        {
            _issues.Clear();
            _issues.AddRange(issues.Where(i => i != null).OrderByDescending(i => i.Severity));
            _fold.Clear();
            EnableInClassList("ages-issues--empty", _issues.Count == 0);
            int errors = _issues.Count(i => i.Severity == AgesSeverity.Error);
            int warnings = _issues.Count(i => i.Severity == AgesSeverity.Warning);
            _fold.text = _issues.Count == 0 ? "No issues"
                : $"{_issues.Count} issue{(_issues.Count == 1 ? "" : "s")}" +
                  (errors > 0 ? $" ({errors} error{(errors == 1 ? "" : "s")})" : warnings > 0 ? $" ({warnings} warning{(warnings == 1 ? "" : "s")})" : "");
            int fixable = Fixable.Count();
            if (fixable >= 2)
            {
                var all = new Button(() => FixAll()) { text = $"Fix all ({fixable})", tooltip = "Run every fix below for errors and warnings, as one undo step" };
                all.AddToClassList("ages-issues__fixall");
                _fold.Add(all);
            }
            foreach (var issue in _issues) _fold.Add(Row(issue));
        }

        VisualElement Row(AgesIssue issue)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-issue");
            var icon = new Image { image = AgesStyles.Icon(AgesIssue.IconName(issue.Severity)) };
            icon.AddToClassList("ages-issue__icon");
            row.Add(icon);
            var text = new Label(issue.Message);
            text.AddToClassList("ages-issue__text");
            row.Add(text);
            if (issue.Fix != null)
            {
                var fix = new Button(() =>
                {
                    RunFix(issue);
                    Fixed?.Invoke();
                }) { text = issue.FixLabel ?? "Fix", tooltip = "Fix this issue. One undo step." };
                fix.AddToClassList("ages-issue__fix");
                row.Add(fix);
            }
            if (issue.Context != null)
            {
                row.tooltip = "Click to select " + issue.Context.name;
                row.RegisterCallback<ClickEvent>(e =>
                {
                    if (e.target is Button) return;
                    EditorGUIUtility.PingObject(issue.Context);
                    Selection.activeObject = issue.Context;
                });
            }
            return row;
        }
    }
}

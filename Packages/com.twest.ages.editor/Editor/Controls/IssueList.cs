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

        public AgesIssue At(string propertyPath)
        {
            PropertyPath = propertyPath;
            return this;
        }

        internal static string IconName(AgesSeverity s) =>
            s == AgesSeverity.Error ? "console.erroricon.sml" : s == AgesSeverity.Warning ? "console.warnicon.sml" : "console.infoicon.sml";
    }

    /// <summary>Validation results with severity icons, click-to-ping and fix buttons. Hidden when empty.</summary>
    public sealed class IssueList : VisualElement
    {
        readonly Foldout _fold = new Foldout { value = true };
        readonly List<AgesIssue> _issues = new List<AgesIssue>();

        /// <summary>Raised after a fix ran, so the owner can re-validate.</summary>
        public event Action Fixed;

        public IReadOnlyList<AgesIssue> Issues => _issues;

        public IssueList()
        {
            AddToClassList("ages-issues");
            Add(_fold);
            Set(Array.Empty<AgesIssue>());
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
                    issue.Fix();
                    Fixed?.Invoke();
                }) { text = issue.FixLabel ?? "Fix" };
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

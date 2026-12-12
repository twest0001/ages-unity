// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.EditorKit
{
    /// <summary>
    /// Base class of every AGES custom inspector (docs/EDITOR-UX.md section 5): AGES styles,
    /// a header strip (type, docs link), the body (default fields unless overridden), and
    /// an issue list re-validated on every change. Subclasses add [CustomEditor(typeof(T))]
    /// and [CanEditMultipleObjects].
    /// </summary>
    public abstract class AgesInspector : Editor
    {
        protected IssueList Issues { get; private set; }

        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.style.backgroundColor = Color.clear; // inspectors keep the Inspector's own background

            var header = new VisualElement();
            header.AddToClassList("ages-row");
            header.style.marginBottom = 4;
            var type = new Label(ObjectNames.NicifyVariableName(target.GetType().Name));
            type.AddToClassList("ages-muted");
            type.AddToClassList("ages-grow");
            header.Add(type);
            BuildHeader(header);
            string help = target.GetType().GetCustomAttribute<HelpURLAttribute>()?.URL;
            if (!string.IsNullOrEmpty(help))
            {
                var docs = new Button(() => AgesDocs.Open(help)) { text = "?", tooltip = "Documentation" };
                docs.AddToClassList("ages-icon-button");
                header.Add(docs);
            }
            root.Add(header);

            var body = new VisualElement();
            BuildBody(body);
            root.Add(body);

            Issues = new IssueList();
            Issues.Fixed += Revalidate;
            root.Add(Issues);
            Revalidate();
            root.TrackSerializedObjectValue(serializedObject, _ => Revalidate());
            return root;
        }

        /// <summary>Add chips or buttons to the header row (e.g. a CookStatusView chip).</summary>
        protected virtual void BuildHeader(VisualElement header) { }

        /// <summary>Default: every visible serialized field as a PropertyField.</summary>
        protected virtual void BuildBody(VisualElement body) => AddFields(body);

        /// <summary>Validation of one target; called for each selected object.</summary>
        protected virtual IEnumerable<AgesIssue> Validate(Object target) => Enumerable.Empty<AgesIssue>();

        protected void Revalidate()
        {
            if (Issues == null) return;
            var all = new List<AgesIssue>();
            foreach (var t in targets)
            {
                if (t == null) continue;
                try { all.AddRange(Validate(t)); }
                catch (Exception e) { all.Add(AgesIssue.Error($"Validation threw {e.GetType().Name}: {e.Message}", t)); }
            }
            Issues.Set(all);
        }

        /// <summary>Adds PropertyFields for the visible fields, skipping m_Script and <paramref name="exclude"/>.</summary>
        protected void AddFields(VisualElement parent, params string[] exclude)
        {
            var it = serializedObject.GetIterator();
            bool enter = true;
            while (it.NextVisible(enter))
            {
                enter = false;
                if (it.propertyPath == "m_Script" || exclude.Contains(it.propertyPath)) continue;
                var field = new PropertyField(it.Copy());
                field.Bind(serializedObject);
                parent.Add(field);
            }
        }

        /// <summary>A PropertyField for one field by path, bound.</summary>
        protected PropertyField Field(string path, string label = null)
        {
            var p = serializedObject.FindProperty(path);
            if (p == null) throw new ArgumentException($"{target.GetType().Name} has no serialized field '{path}'");
            var f = label == null ? new PropertyField(p) : new PropertyField(p, label);
            f.Bind(serializedObject);
            return f;
        }
    }
}

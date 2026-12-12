// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Motion.EditorTools
{
    /// <summary>Fill and build a motion database: its clips, build progress and statistics.</summary>
    [AgesCapture(900, 600, Name = "motion-database")]
    public sealed class AgesMotionDatabaseWindow : AgesWindow
    {
        protected override string SystemName => "motion";
        protected override string SystemPackage => "com.twest.ages.motion";
        protected override string DocsUrl => "Packages/com.twest.ages.motion/README.md";
        protected override int RefreshMs => 500;

        [SerializeField] AgesMotionDatabase m_Database;
        ObjectField _picker;
        VisualElement _body;
        StatsPanel _stats;
        string _lastBuild = "";

        [MenuItem("Window/AGES/Motion/Motion Database", priority = 2201)]
        [AgesTool("com.twest.ages.motion", "Motion Database", Description = "Clips, build and statistics of a motion database.", Order = 51)]
        public static void Open() => GetWindow<AgesMotionDatabaseWindow>("Motion Database");

        public static void Open(AgesMotionDatabase database)
        {
            var window = GetWindow<AgesMotionDatabaseWindow>("Motion Database");
            window.Show(database);
        }

        /// <summary>What stops a database from being built.</summary>
        public static IEnumerable<AgesIssue> Problems(AgesMotionDatabase d)
        {
            if (d.schema == null) yield return AgesIssue.Warning("Set Schema.", d).At("schema")
                .WithFix("Create schema", () => AgesFixes.Assign(d, "schema", AgesFixes.CreateAsset<AgesMotionSchema>("Motion")));
            if (d.entries.Count == 0) yield return AgesIssue.Warning("Add at least one clip: press + in the Entries list.", d);
            for (int i = 0; i < d.entries.Count; i++)
            {
                var clip = d.entries[i].clip;
                if (clip == null) yield return AgesIssue.Warning($"Entry {i} has no clip: assign one or remove the entry.", d)
                    .WithFix("Remove entries without a clip", () => AgesUndo.Modify(d, "Remove empty entries", () => d.entries.RemoveAll(e => e.clip == null)));
                else if (d.schema != null && clip.skeleton != d.schema.skeleton)
                    yield return AgesIssue.Error($"{clip.name} is on another skeleton than the schema: use a clip made for the schema's skeleton, or remove the entry.", clip);
            }
        }

        protected override void BuildContent(VisualElement content)
        {
            _picker = new ObjectField { objectType = typeof(AgesMotionDatabase), allowSceneObjects = false, value = m_Database };
            _picker.style.minWidth = 220;
            _picker.RegisterValueChangedCallback(e => Show((AgesMotionDatabase)e.newValue));
            Toolbar.Add(_picker);
            Toolbar.Add(new ToolbarButton(Build) { text = "Build", tooltip = "Cook the schema, the clips and the search index." });
            Toolbar.Add(new ToolbarButton(AddSelectedClips) { text = "Add Selected Clips", tooltip = "Add the AGES clips selected in the Project window." });

            _body = new ScrollView();
            _body.style.flexGrow = 1;
            content.Add(_body);
            if (m_Database == null && Selection.activeObject is AgesMotionDatabase selected) m_Database = selected;
            Show(m_Database);
        }

        void Show(AgesMotionDatabase database)
        {
            m_Database = database;
            if (_body == null) return;
            _picker.SetValueWithoutNotify(database);
            _body.Clear();
            _stats = null;
            if (database == null)
            {
                _body.Add(new HelpBox("Pick a motion database, or create one with Assets > Create > AGES > Animation > Motion Database.",
                    HelpBoxMessageType.Info));
                return;
            }
            var serialized = new SerializedObject(database);
            var entries = new PropertyField(serialized.FindProperty("entries"));
            entries.Bind(serialized);
            _stats = new StatsPanel();
            _body.Add(_stats);
            _body.Add(entries);
            Refresh();
        }

        void AddSelectedClips()
        {
            if (m_Database == null) return;
            var clips = Selection.GetFiltered<AgesClip>(SelectionMode.Assets)
                .Where(c => m_Database.entries.All(e => e.clip != c)).OrderBy(c => c.name).ToList();
            if (clips.Count == 0) return;
            AgesUndo.Record(m_Database, "Add Clips");
            foreach (var clip in clips) m_Database.entries.Add(new AgesMotionEntry { clip = clip, loop = clip.Looping });
            AgesUndo.Changed(m_Database);
            Show(m_Database);
        }

        void Build()
        {
            var database = m_Database;
            if (database == null) return;
            int progress = Progress.Start("Building " + database.name);
            var clock = System.Diagnostics.Stopwatch.StartNew();
            try
            {
                var inputs = new List<AgesCookedAsset>();
                if (database.schema != null) inputs.Add(database.schema);
                inputs.AddRange(database.entries.Select(e => e.clip).Where(c => c != null).Distinct());
                for (int i = 0; i < inputs.Count; i++)
                {
                    Progress.Report(progress, i / (float)(inputs.Count + 1), inputs[i].name);
                    if (AgesCooker.IsStale(inputs[i])) AgesCooker.Cook(inputs[i]);
                }
                Progress.Report(progress, inputs.Count / (float)(inputs.Count + 1), "search index");
                bool ok = AgesCooker.Cook(database);
                AssetDatabase.SaveAssetIfDirty(database);
                _lastBuild = ok ? $"Built in {clock.Elapsed.TotalSeconds:F1} s" : "Build failed: " + database.CookError;
                Progress.Finish(progress, ok ? Progress.Status.Succeeded : Progress.Status.Failed);
            }
            catch
            {
                Progress.Finish(progress, Progress.Status.Failed);
                throw;
            }
            Refresh();
        }

        protected override void OnRefresh()
        {
            var d = m_Database;
            if (_stats == null || d == null) return;
            _stats.Set("Clips", d.entries.Count.ToString());
            _stats.Set("Seconds of animation", d.entries.Where(e => e.clip != null).Sum(e => e.clip.Duration).ToString("F1"));
            _stats.Set("Poses", d.IsCooked ? d.PoseCount.ToString("N0") : "—");
            _stats.Set("Feature dimensions", d.IsCooked ? d.FeatureDimensions.ToString() : "—");
            _stats.Set("Search index", d.IsCooked ? EditorUtility.FormatBytes(d.IndexBytes) : "—");
            _stats.Set("State", !d.IsCooked ? "Not built" : AgesCooker.IsStale(d) ? "Out of date" : "Up to date",
                !d.IsCooked ? AgesStatus.Off : AgesCooker.IsStale(d) ? AgesStatus.Warn : AgesStatus.Ok);
            _stats.Set("Last build", _lastBuild.Length > 0 ? _lastBuild : "—");
        }
    }
}

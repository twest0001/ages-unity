// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Replay.Editor
{
    public enum ReplayFileState { Final, Live, Crashed, Unreadable }

    /// <summary>One file in the browser's list.</summary>
    public sealed class ReplayBrowserEntry
    {
        public string Path;
        public string Name => System.IO.Path.GetFileNameWithoutExtension(Path);
        public DateTime Date;
        public long Size;
        public double Duration;
        public ReplayFileState State;
        public string Version = "";
        public string Error = "";

        public static ReplayBrowserEntry Read(string path)
        {
            var info = new FileInfo(path);
            var e = new ReplayBrowserEntry { Path = path, Date = info.LastWriteTime, Size = info.Length };
            try
            {
                var d = ReplayFile.Describe(ReadShared(path), full: false);
                e.Duration = d.duration;
                e.Version = d.gameVersion ?? "";
                if (d.createdUnixMs > 0) e.Date = d.Created;
                e.State = d.finalized ? ReplayFileState.Final
                    : d.live && (DateTime.Now - info.LastWriteTime).TotalSeconds < 10 ? ReplayFileState.Live
                    : ReplayFileState.Crashed;
            }
            catch (Exception x)
            {
                e.State = ReplayFileState.Unreadable;
                e.Error = x.Message;
            }
            return e;
        }

        /// <summary>The bytes of a file that may still be written to.</summary>
        public static byte[] ReadShared(string path)
        {
            using var f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            var data = new byte[f.Length];
            int at = 0;
            while (at < data.Length)
            {
                int n = f.Read(data, at, data.Length - at);
                if (n <= 0) break;
                at += n;
            }
            if (at != data.Length) Array.Resize(ref data, at);
            return data;
        }
    }

    [AgesCapture(1000, 640)]
    public sealed class ReplayBrowserWindow : AgesWindow
    {
        const string FolderPref = "Ages.Replay.Browser.Folder";

        protected override string SystemName => ReplaySystem.Name;
        protected override string SystemPackage => ReplayEditorCommon.Package;
        protected override string DocsUrl => ReplayEditorCommon.Docs;
        protected override int RefreshMs => 1000;

        readonly List<ReplayBrowserEntry> _all = new List<ReplayBrowserEntry>();
        readonly List<ReplayBrowserEntry> _shown = new List<ReplayBrowserEntry>();
        readonly Queue<string> _scan = new Queue<string>();
        int _scanTotal, _progress = -1;
        string _filter = "";
        TextField _folder;
        MultiColumnListView _list;
        ScrollView _detail;
        TimelineStrip _timeline;
        ReplayBrowserEntry _selected;
        ReplayDescription _description;
        VisualElement _actions;
        Label _empty;

        public string Folder => _folder != null ? _folder.value : DefaultFolder;
        public IReadOnlyList<ReplayBrowserEntry> Entries => _all;
        public ReplayBrowserEntry Selected => _selected;

        static string DefaultFolder => Path.Combine(Application.persistentDataPath, "Replays");

        static GUIContent WindowTitle => new GUIContent("Replay Browser", Icon("ReplayAsset"));

        void OnEnable() => titleContent = WindowTitle;

        [MenuItem("Window/AGES/Replay/Replay Browser", false, 3000)]
        [AgesTool(ReplayEditorCommon.Package, "Replay Browser", Description = "Find, inspect, play, recover and clip replay files.")]
        public static ReplayBrowserWindow Open()
        {
            var w = GetWindow<ReplayBrowserWindow>();
            w.titleContent = WindowTitle;
            return w;
        }

        public static void Open(string path)
        {
            var w = Open();
            w.SetFolder(Path.GetDirectoryName(Path.GetFullPath(path)));
            w.Select(Path.GetFullPath(path));
        }

        internal static Texture2D Icon(string name) =>
            AssetDatabase.LoadAssetAtPath<Texture2D>($"Packages/{ReplayEditorCommon.Package}/Editor/Icons/{name}.png");

        protected override void BuildContent(VisualElement content)
        {
            _folder = new TextField { value = EditorPrefs.GetString(FolderPref, DefaultFolder), isDelayed = true };
            _folder.style.minWidth = 220;
            _folder.style.flexGrow = 1;
            _folder.tooltip = "Folder to list";
            _folder.RegisterValueChangedCallback(e => SetFolder(e.newValue));
            var bar = new VisualElement();
            bar.AddToClassList("ages-row");
            bar.Add(_folder);
            bar.Add(new Button(PickFolder) { text = "Choose…", tooltip = "Pick a folder" });
            bar.Add(new Button(() => SetFolder(DefaultFolder)) { text = "Player data", tooltip = DefaultFolder });
            bar.Add(new Button(() => SetFolder(Application.dataPath)) { text = "Assets" });
            bar.Add(new Button(Scan) { text = "Rescan" });
            AddSearch(bar, f => { _filter = f ?? ""; Filter(); });
            content.Add(bar);

            var split = new TwoPaneSplitView(0, 220, TwoPaneSplitViewOrientation.Vertical);
            split.style.flexGrow = 1;
            var top = new VisualElement();
            _list = new MultiColumnListView { itemsSource = _shown, fixedItemHeight = 20, selectionType = SelectionType.Single };
            Column("Name", 260, e => e.Name);
            Column("Date", 130, e => e.Date.ToString("yyyy-MM-dd HH:mm"));
            Column("Duration", 80, e => ReplayEditorCommon.Clock(e.Duration));
            Column("Size", 80, e => ReplayEditorCommon.Bytes(e.Size));
            Column("State", 80, e => e.State == ReplayFileState.Live ? "LIVE" : e.State.ToString().ToLowerInvariant());
            Column("Version", 90, e => e.Version);
            _list.selectionChanged += _ => Show(_list.selectedItem as ReplayBrowserEntry);
            _list.itemsChosen += _ => { if (_selected != null) ReplayPlayModeLauncher.Play(_selected.Path); };
            _list.style.flexGrow = 1;
            top.Add(_list);
            _empty = new Label("No .agrp files in this folder. Record one with a Replay Recorder, or choose another folder.");
            _empty.AddToClassList("ages-muted");
            _empty.style.whiteSpace = WhiteSpace.Normal;
            top.Add(_empty);
            split.Add(top);
            _detail = new ScrollView(ScrollViewMode.Vertical);
            split.Add(_detail);
            content.Add(split);
            Scan();
        }

        void Column(string title, float width, Func<ReplayBrowserEntry, string> text)
        {
            _list.columns.Add(new Column
            {
                title = title,
                width = width,
                stretchable = title == "Name",
                makeCell = () =>
                {
                    var l = new Label();
                    l.AddToClassList("ages-ellipsis");
                    return l;
                },
                bindCell = (v, i) =>
                {
                    if (i >= 0 && i < _shown.Count) ((Label)v).text = ((Label)v).tooltip = text(_shown[i]);
                },
            });
        }

        void PickFolder()
        {
            string picked = EditorUtility.OpenFolderPanel("Replay folder", Folder, "");
            if (!string.IsNullOrEmpty(picked)) SetFolder(picked);
        }

        public void SetFolder(string folder)
        {
            if (_folder == null || string.IsNullOrEmpty(folder)) return;
            _folder.SetValueWithoutNotify(folder);
            EditorPrefs.SetString(FolderPref, folder);
            Scan();
        }

        static IEnumerable<string> Files(string folder) =>
            Directory.Exists(folder)
                ? Directory.EnumerateFiles(folder, "*" + ReplayFile.Extension, SearchOption.AllDirectories)
                : Enumerable.Empty<string>();

        /// <summary>Re-reads the folder, one file per editor tick.</summary>
        public void Scan()
        {
            StopScan();
            _all.Clear();
            foreach (var f in Files(Folder).Take(2000)) _scan.Enqueue(Path.GetFullPath(f));
            _scanTotal = _scan.Count;
            Filter();
            if (_scanTotal == 0) return;
            _progress = Progress.Start("Reading replays", Folder);
            EditorApplication.update += ScanStep;
        }

        /// <summary>Reads the whole folder at once (tests and batch runs).</summary>
        public void ScanNow()
        {
            Scan();
            while (_scan.Count > 0) ScanStep();
        }

        void ScanStep()
        {
            if (_scan.Count > 0)
            {
                var path = _scan.Dequeue();
                if (File.Exists(path)) _all.Add(ReplayBrowserEntry.Read(path));
                if (_progress >= 0) Progress.Report(_progress, _scanTotal - _scan.Count, _scanTotal);
            }
            if (_scan.Count == 0)
            {
                StopScan();
                Filter();
            }
        }

        void StopScan()
        {
            EditorApplication.update -= ScanStep;
            _scan.Clear();
            if (_progress >= 0) Progress.Remove(_progress);
            _progress = -1;
        }

        void OnDisable() => StopScan();

        void Filter()
        {
            _shown.Clear();
            _shown.AddRange(_all.Where(e => _filter.Length == 0 || e.Name.IndexOf(_filter, StringComparison.OrdinalIgnoreCase) >= 0)
                                .OrderByDescending(e => e.Date));
            if (_list == null) return;
            _list.RefreshItems();
            _empty.style.display = _shown.Count == 0 && _scan.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            if (_selected != null && !_shown.Any(e => e.Path == _selected.Path)) Show(null);
        }

        public void Select(string path)
        {
            while (_scan.Count > 0) ScanStep();
            int i = _shown.FindIndex(e => e.Path == path);
            if (i < 0) return;
            _list.SetSelection(i);
            Show(_shown[i]);
        }

        void Show(ReplayBrowserEntry entry)
        {
            _selected = entry;
            _description = null;
            if (_detail == null) return;
            _detail.Clear();
            if (entry == null) return;

            var title = new Label(entry.Path);
            title.AddToClassList("ages-muted");
            title.AddToClassList("ages-ellipsis");
            title.tooltip = entry.Path;
            _detail.Add(title);

            try
            {
                if (entry.State == ReplayFileState.Unreadable) throw new InvalidDataException(entry.Error);
                _description = ReplayFile.Describe(ReplayBrowserEntry.ReadShared(entry.Path));
            }
            catch (Exception x)
            {
                _detail.Add(new HelpBox(x.Message, HelpBoxMessageType.Warning));
            }

            _actions = new VisualElement();
            _actions.AddToClassList("ages-row");
            _actions.AddToClassList("ages-wrap");
            BuildActions(entry);
            _detail.Add(_actions);

            if (_description == null) return;
            _timeline = new TimelineStrip();
            ReplayEditorCommon.FillTimeline(_timeline, _description);
            _detail.Add(_timeline);
            var classes = new AgesSection($"Classes ({_description.classes.Length})", "replay-browser-classes", false);
            var classList = new VisualElement();
            ReplayEditorCommon.FillClasses(classList, _description);
            classes.Add(classList);
            var markers = new AgesSection($"Markers ({_description.markers.Length})", "replay-browser-markers");
            var markerList = new VisualElement();
            ReplayEditorCommon.FillMarkers(markerList, _description, t => _timeline.Time = t);
            markers.Add(markerList);
            _detail.Add(markers);
            _detail.Add(classes);
            var info = new AgesSection("Details", "replay-browser-info", false);
            var stats = new StatsPanel();
            foreach (var (key, value) in ReplayEditorCommon.Facts(_description)) stats.Set(key, value);
            info.Add(stats);
            _detail.Add(info);
        }

        void BuildActions(ReplayBrowserEntry entry)
        {
            _actions.Clear();
            var play = new Button(() => ReplayPlayModeLauncher.Play(entry.Path)) { text = "Play in Play Mode" };
            play.SetEnabled(_description != null);
            _actions.Add(play);

            string assetPath = AssetPath(entry.Path);
            var inspect = new Button(() =>
            {
                var asset = AssetDatabase.LoadAssetAtPath<ReplayAsset>(assetPath);
                Selection.activeObject = asset;
                EditorGUIUtility.PingObject(asset);
            }) { text = "Inspect", tooltip = "Select the imported asset (files under Assets only)" };
            inspect.SetEnabled(assetPath != null);
            _actions.Add(inspect);

            if (entry.State == ReplayFileState.Crashed)
                _actions.Add(new Button(() => Recover(entry)) { text = "Recover", tooltip = "Write a finalized copy of the readable part" });

            var seconds = new FloatField { value = 30, tooltip = "Clip length in seconds" };
            seconds.style.width = 50;
            Button clip = null;
            clip = new Button(() =>
            {
                var entries = new List<AgesDropdown.Entry>
                {
                    new AgesDropdown.Entry { Path = "Last " + seconds.value + " s", Payload = _description.start + _description.duration },
                };
                for (int i = 0; i < _description.markers.Length; i++)
                {
                    var m = _description.markers[i];
                    entries.Add(new AgesDropdown.Entry
                    {
                        Path = $"Before marker {i + 1}: {m.name} ({ReplayEditorCommon.Clock(m.start - _description.start)})".Replace('/', '∕'),
                        Payload = m.start,
                    });
                }
                AgesDropdown.Show(clip, "Save clip", entries, o => SaveClip(entry, (double)o - seconds.value, (double)o));
            }) { text = "Save clip ▾" };
            clip.SetEnabled(_description != null);
            _actions.Add(clip);
            _actions.Add(seconds);

            _actions.Add(new Button(() => EditorUtility.RevealInFinder(entry.Path)) { text = "Reveal" });
            var delete = new Button(() => ConfirmDelete(entry)) { text = "Delete" };
            _actions.Add(delete);
        }

        void ConfirmDelete(ReplayBrowserEntry entry)
        {
            _actions.Clear();
            var question = new Label($"Delete {entry.Name}?");
            question.AddToClassList("ages-bold");
            _actions.Add(question);
            _actions.Add(new Button(() => Delete(entry)) { text = "Delete file" });
            _actions.Add(new Button(() => BuildActions(entry)) { text = "Cancel" });
        }

        public void Delete(ReplayBrowserEntry entry)
        {
            string asset = AssetPath(entry.Path);
            if (asset != null) AssetDatabase.MoveAssetToTrash(asset);
            else File.Delete(entry.Path);
            _all.RemoveAll(e => e.Path == entry.Path);
            Show(null);
            Filter();
        }

        public string Recover(ReplayBrowserEntry entry) => Run("Recovering " + entry.Name, () => ReplayFileActions.Recover(entry.Path));

        public string SaveClip(ReplayBrowserEntry entry, double from, double to) => Run("Saving clip of " + entry.Name, () =>
        {
            var clip = ReplayClip.Extract(ReplayBrowserEntry.ReadShared(entry.Path), from, to);
            string target = ReplayFileActions.Unique(entry.Path, "-clip");
            File.WriteAllBytes(target, clip);
            ReplayFileActions.ImportIfAsset(target);
            return target;
        });

        string Run(string title, Func<string> work)
        {
            int id = Progress.Start(title);
            try
            {
                string target = work();
                Progress.Finish(id);
                Scan();
                Select(Path.GetFullPath(target));
                ShowNotification(new GUIContent("Wrote " + Path.GetFileName(target)));
                return target;
            }
            catch (Exception e)
            {
                Progress.Finish(id, Progress.Status.Failed);
                Debug.LogError($"[ages:replay] {title} failed: {e.Message}");
                return null;
            }
        }

        static string AssetPath(string path)
        {
            string full = Path.GetFullPath(path).Replace('\\', '/');
            string root = Path.GetFullPath(Application.dataPath).Replace('\\', '/');
            return full.StartsWith(root + "/") ? "Assets" + full.Substring(root.Length) : null;
        }

        protected override void OnRefresh()
        {
            // A growing file: refresh its row.
            for (int i = 0; i < _all.Count; i++)
                if (_all[i].State == ReplayFileState.Live && File.Exists(_all[i].Path))
                {
                    _all[i] = ReplayBrowserEntry.Read(_all[i].Path);
                    Filter();
                }
        }

        protected override string StatusText() =>
            _scan.Count > 0 ? $"Reading {_scanTotal - _scan.Count}/{_scanTotal}…" : $"{_shown.Count} replays · {base.StatusText()}";
    }
}

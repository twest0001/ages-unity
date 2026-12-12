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

namespace Ages.Credits.EditorTools
{
    /// <summary>
    /// Window > AGES > Credits > Licenses: every imported asset's licence record, the problems (credit needed,
    /// non-commercial, unknown), and the generated CREDITS file.
    /// </summary>
    [AgesCapture(1000, 640)]
    public sealed class LicenceWindow : AgesWindow
    {
        protected override string DocsUrl => "Packages/com.twest.ages.credits/Documentation~/index.md";
        protected override string Title => "Licenses";

        LicenceFile _file;
        List<LicenceRecord> _shown = new List<LicenceRecord>();
        ListView _list;
        Label _empty;
        VisualElement _detail, _settings;
        string _filter = "";
        string _selectedId;

        [MenuItem("Window/AGES/Credits/Licenses")]
        [AgesTool("com.twest.ages.credits", "Licenses", Description = "License record of every imported asset, license problems, and the CREDITS file.", Order = 0)]
        public static void Open() => GetWindow<LicenceWindow>("Licenses");

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, s => { _filter = s ?? ""; Reload(); });
            Toolbar.Add(new Button(AddFromSelection) { text = "Add from selection", tooltip = "Add a record for the assets selected in the Project window." });
            Toolbar.Add(new Button(() => { CreditsGenerator.Write(LicenceStore.Load(), LicenceStore.Folder); ShowNotification(new GUIContent("Credits files updated")); Refresh(); })
                { text = "Update credits", tooltip = "Rewrite CREDITS.md and the in-game credits text." });
            Toolbar.Add(new Button(() => Select(LicenceStore.Folder + "/" + CreditsGenerator.MarkdownName)) { text = "Show CREDITS", tooltip = "Select the generated CREDITS.md in the Project window." });

            var split = new TwoPaneSplitView(0, 300, TwoPaneSplitViewOrientation.Horizontal);
            split.style.flexGrow = 1;

            var left = new VisualElement();
            _list = new ListView(_shown, 26, MakeRow, BindRow) { selectionType = SelectionType.Single, showAlternatingRowBackgrounds = AlternatingRowBackground.ContentOnly };
            _list.style.flexGrow = 1;
            _list.selectionChanged += _ => { _selectedId = (_list.selectedItem as LicenceRecord)?.id; BuildDetail(); };
            left.Add(_list);
            var empty = new Label("No records yet. Assets set up with Asset Fetch get one automatically. Select assets in the Project window and press Add from selection for anything else.");
            empty.name = "empty";
            _empty = empty;
            empty.AddToClassList("ages-empty");
            left.Add(empty);
            split.Add(left);

            var right = new ScrollView(ScrollViewMode.Vertical);
            _detail = new VisualElement();
            right.Add(_detail);
            _settings = new VisualElement();
            right.Add(_settings);
            split.Add(right);
            content.Add(split);
            Reload();
        }

        protected override void OnRefresh() => Reload();

        protected override string StatusText()
        {
            int n = _file?.records.Count ?? 0;
            return $"{n} record(s) · {LicenceStore.FilePath}";
        }

        VisualElement MakeRow()
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new StatusChip { name = "chip" });
            var name = new Label { name = "name" };
            name.AddToClassList("ages-grow");
            name.AddToClassList("ages-ellipsis");
            row.Add(name);
            var lic = new Label { name = "lic" };
            lic.AddToClassList("ages-muted");
            row.Add(lic);
            return row;
        }

        void BindRow(VisualElement row, int i)
        {
            var r = _shown[i];
            var info = r.Licence;
            var status = info.Id == LicenceCatalog.Unknown || (info.NonCommercial && (_file?.settings.commercialGame ?? true)) ? AgesStatus.Error
                : info.RequiresCredit || info.NoDerivatives || info.ShareAlike || !info.Known ? AgesStatus.Warn : AgesStatus.Ok;
            row.Q<StatusChip>("chip").Set(status, "", info.Name);
            row.Q<Label>("name").text = string.IsNullOrEmpty(r.name) ? "(unnamed)" : r.name;
            row.Q<Label>("lic").text = info.Id;
        }

        void Reload()
        {
            if (_list == null) return;
            _file = LicenceStore.Load();
            string f = _filter.Trim();
            _shown = _file.records
                .Where(r => f.Length == 0 || string.Join(" ", r.name, r.author, r.source, r.licenceId, r.notes).IndexOf(f, StringComparison.OrdinalIgnoreCase) >= 0)
                .OrderBy(r => r.name, StringComparer.OrdinalIgnoreCase).ToList();
            _list.itemsSource = _shown;
            _list.Rebuild();
            if (_empty != null) _empty.style.display = _shown.Count == 0 ? DisplayStyle.Flex : DisplayStyle.None;
            int sel = _shown.FindIndex(r => r.id == _selectedId);
            if (sel >= 0) _list.SetSelectionWithoutNotify(new[] { sel });
            BuildDetail();
            BuildSettings();
            Issues?.Set(ToIssues(LicenceChecker.CheckProject()));
        }

        IEnumerable<AgesIssue> ToIssues(List<LicenceProblem> problems)
        {
            foreach (var p in problems)
            {
                var issue = new AgesIssue { Severity = p.Severity, Message = p.Message };
                string id = p.RecordId, path = p.Path;
                switch (p.Code)
                {
                    case LicenceProblemCode.NoLicenceText:
                        issue = issue.WithFix(p.FixLabel, () => Edit(id, r => r.licenceText = LicenceCatalog.Snapshot(r.licenceId, DateTime.UtcNow)));
                        break;
                    case LicenceProblemCode.FilesMissing:
                        issue = issue.WithFix(p.FixLabel, () => LicenceStore.Remove(id));
                        break;
                    case LicenceProblemCode.CreditsOutOfDate:
                        issue = issue.WithFix(p.FixLabel, () => CreditsGenerator.Write(LicenceStore.Load(), LicenceStore.Folder));
                        break;
                    case LicenceProblemCode.Unrecorded:
                        issue = issue.WithFix(p.FixLabel, () => LicenceStore.AddOrUpdate(new LicenceRecord
                            { name = Path.GetFileName(path), source = "Unknown", paths = { path }, licenceId = LicenceCatalog.Unknown }));
                        break;
                }
                yield return issue;
            }
        }

        void AddFromSelection()
        {
            var paths = Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).Where(p => p.StartsWith("Assets/")).ToList();
            if (paths.Count == 0) { ShowNotification(new GUIContent("Select assets in the Project window first")); return; }
            var rec = LicenceStore.AddOrUpdate(new LicenceRecord { name = Path.GetFileNameWithoutExtension(paths[0]), source = "Unknown", paths = paths });
            _selectedId = rec.id;
            Reload();
        }

        static void Select(string assetPath)
        {
            var o = AssetDatabase.LoadMainAssetAtPath(assetPath);
            if (o != null) { Selection.activeObject = o; EditorGUIUtility.PingObject(o); }
        }

        void Edit(string id, Action<LicenceRecord> change)
        {
            var file = LicenceStore.Load();
            var r = file.Find(id);
            if (r == null) return;
            change(r);
            LicenceStore.Save(file);
        }

        void BuildDetail()
        {
            _detail.Clear();
            var r = _file?.Find(_selectedId);
            if (r == null)
            {
                var hint = new Label("Select a record to see and edit it.");
                hint.AddToClassList("ages-empty");
                _detail.Add(hint);
                return;
            }
            string id = r.id;
            var sec = new AgesSection("Asset", "Ages.Credits.Asset");
            Field(sec, "Name", r.name, v => Edit(id, x => x.name = v));
            Field(sec, "Source", r.source, v => Edit(id, x => x.source = v), "Where it came from: Poly Haven, Sketchfab, Fab, Unity Asset Store, ...");
            Field(sec, "Author", r.author, v => Edit(id, x => x.author = v));
            Field(sec, "Author link", r.authorUrl, v => Edit(id, x => x.authorUrl = v));
            Field(sec, "Source page", r.sourceUrl, v => Edit(id, x => x.sourceUrl = v));
            var imported = new Label("Imported " + (string.IsNullOrEmpty(r.importedUtc) ? "(date unknown)" : r.importedUtc));
            imported.AddToClassList("ages-muted");
            sec.Add(imported);
            var open = new Button(() => { if (!string.IsNullOrEmpty(r.sourceUrl)) Application.OpenURL(r.sourceUrl); }) { text = "Open source page" };
            open.SetEnabled(!string.IsNullOrEmpty(r.sourceUrl));
            sec.Add(open);
            _detail.Add(sec);

            var lic = new AgesSection("License", "Ages.Credits.Licence");
            var ids = LicenceCatalog.Ids.ToList();
            if (!ids.Contains(r.licenceId)) ids.Add(r.licenceId);
            var drop = new DropdownField("License", ids.Select(i => i + "  " + LicenceCatalog.Get(i).Name).ToList(), Mathf.Max(0, ids.IndexOf(r.licenceId)));
            drop.RegisterValueChangedCallback(_ =>
            {
                string newId = ids[drop.index];
                Edit(id, x =>
                {
                    x.licenceId = newId;
                    x.licenceUrl = LicenceCatalog.Get(newId).Url;
                    x.licenceText = newId == LicenceCatalog.Unknown ? "" : LicenceCatalog.Snapshot(newId, DateTime.UtcNow);
                });
                Reload();
            });
            lic.Add(drop);
            var info = r.Licence;
            var facts = new Label(info.Summary);
            facts.AddToClassList("ages-muted");
            facts.style.whiteSpace = WhiteSpace.Normal;
            lic.Add(facts);
            Field(lic, "License link", r.licenceUrl, v => Edit(id, x => x.licenceUrl = v));
            var text = new TextField("License text") { multiline = true, value = r.licenceText, isDelayed = true };
            text.style.minHeight = 70;
            text.RegisterValueChangedCallback(e => Edit(id, x => x.licenceText = e.newValue));
            lic.Add(text);
            var proof = new ObjectField("Screenshot or file") { objectType = typeof(UnityEngine.Object), allowSceneObjects = false,
                value = string.IsNullOrEmpty(r.proofPath) ? null : AssetDatabase.LoadMainAssetAtPath(r.proofPath),
                tooltip = "A screenshot or text file of the license page, kept in the project." };
            proof.RegisterValueChangedCallback(e => Edit(id, x => x.proofPath = e.newValue == null ? "" : AssetDatabase.GetAssetPath(e.newValue)));
            lic.Add(proof);
            _detail.Add(lic);

            var credit = new AgesSection("Credits", "Ages.Credits.Credit");
            var inGame = new Toggle("In the credits") { value = r.inGame, tooltip = "Untick for assets used only while building the game." };
            inGame.RegisterValueChangedCallback(e => Edit(id, x => x.inGame = e.newValue));
            credit.Add(inGame);
            Field(credit, "Credit line", r.creditText, v => Edit(id, x => x.creditText = v), "Leave empty to use the generated line.");
            var preview = new Label("Generated: " + CreditsGenerator.CreditLine(r));
            preview.AddToClassList("ages-muted");
            preview.style.whiteSpace = WhiteSpace.Normal;
            credit.Add(preview);
            Field(credit, "Notes", r.notes, v => Edit(id, x => x.notes = v));
            _detail.Add(credit);

            var files = new AgesSection("Files", "Ages.Credits.Files", open: false);
            foreach (string p in r.paths)
            {
                string path = p;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                var l = new Label(path);
                l.AddToClassList("ages-grow");
                l.AddToClassList("ages-ellipsis");
                row.Add(l);
                row.Add(new Button(() => Select(path)) { text = "Show" });
                files.Add(row);
            }
            var remove = new Button(() => { LicenceStore.Remove(id); _selectedId = null; Reload(); }) { text = "Remove record" };
            files.Add(remove);
            _detail.Add(files);
        }

        void Field(VisualElement parent, string label, string value, Action<string> set, string tip = null)
        {
            var f = new TextField(label) { value = value, isDelayed = true, tooltip = tip };
            f.RegisterValueChangedCallback(e => { set(e.newValue); });
            parent.Add(f);
        }

        void BuildSettings()
        {
            _settings.Clear();
            var s = _file.settings;
            var sec = new AgesSection("Project settings", "Ages.Credits.Settings", open: false);
            void Save(Action<CreditsSettings> change) { var f = LicenceStore.Load(); change(f.settings); LicenceStore.Save(f); Reload(); }
            Field(sec, "Game name", s.gameName, v => Save(x => x.gameName = v));
            var commercial = new Toggle("Commercial game") { value = s.commercialGame, tooltip = "The game is sold or earns money. Non-commercial licenses are errors." };
            commercial.RegisterValueChangedCallback(e => Save(x => x.commercialGame = e.newValue));
            sec.Add(commercial);
            var fail = new Toggle("Fail build on license errors") { value = s.failBuildOnErrors };
            fail.RegisterValueChangedCallback(e => Save(x => x.failBuildOnErrors = e.newValue));
            sec.Add(fail);
            var root = new Toggle("Also write CREDITS.md next to Assets") { value = s.writeRootCredits };
            root.RegisterValueChangedCallback(e => Save(x => x.writeRootCredits = e.newValue));
            sec.Add(root);
            Field(sec, "Folders to check", string.Join(", ", s.scanFolders), v =>
                Save(x => x.scanFolders = v.Split(',').Select(t => t.Trim()).Where(t => t.Length > 0).ToList()),
                "Every sub-folder of these folders needs a license record.");
            var extra = new TextField("Extra credits") { multiline = true, value = s.extraCredits, isDelayed = true };
            extra.style.minHeight = 50;
            extra.RegisterValueChangedCallback(e => Save(x => x.extraCredits = e.newValue));
            sec.Add(extra);
            _settings.Add(sec);
        }
    }
}

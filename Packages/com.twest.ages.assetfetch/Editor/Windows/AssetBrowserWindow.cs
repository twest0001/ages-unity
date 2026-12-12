// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>
    /// Window > AGES > Asset Fetch > Asset Browser. One window for every place assets come from: the project's own library,
    /// Poly Haven, ambientCG, Sketchfab (your token), a watched Downloads folder for Fab and Megascans, and the Asset Store cache.
    /// Pick a thumbnail, press the button, and the asset is downloaded, set up and given a licence record.
    /// </summary>
    [AgesCapture(1100, 700)]
    public sealed class AssetBrowserWindow : AgesWindow
    {
        protected override string Title => "Asset Browser";
        protected override string DocsUrl => "Packages/com.twest.ages.assetfetch/Documentation~/index.md";

        enum Tab { Library, PolyHaven, AmbientCg, Sketchfab, Downloads, AssetStore }
        static readonly string[] s_tabNames = { "Project library", "Poly Haven", "ambientCG", "Sketchfab", "Downloads (Fab, Megascans)", "Unity Asset Store" };
        const int PageSize = 24;

        Tab _tab = Tab.Library;
        string _query = "";
        AssetKind _kind = AssetKind.Model;
        string _resolution = "2k";
        string _sfLicence = "cc0";
        int _page;
        string _cursor = "";
        readonly Stack<string> _cursors = new Stack<string>();
        AssetSetupOptions _opts;
        SearchResult _result = new SearchResult();
        RemoteAsset _selected;
        string _selectedLibrary;
        bool _busy;
        string _message = "";
        CancellationTokenSource _cts;

        VisualElement _toolbarRow, _grid, _side, _pager, _body;
        Label _info;

        [MenuItem("Window/AGES/Asset Fetch/Asset Browser")]
        [AgesTool("com.twest.ages.assetfetch", "Asset Browser", Description = "Find, download and automatically set up assets from Poly Haven, ambientCG, Sketchfab, Fab downloads and the Asset Store.", Order = 0)]
        public static void Open() => GetWindow<AssetBrowserWindow>("Asset Browser");

        protected override int RefreshMs => 700;

        protected override void BuildContent(VisualElement content)
        {
            _opts = AssetSetupOptions.Load();
            AddSearch(Toolbar, s => { _query = s ?? ""; if (_tab == Tab.Library) Rebuild(); });
            ((ToolbarSearchField)Toolbar.Q<ToolbarSearchField>()).RegisterCallback<KeyDownEvent>(e =>
            {
                if (e.keyCode == KeyCode.Return || e.keyCode == KeyCode.KeypadEnter) StartSearch();
            });

            var source = new DropdownField(s_tabNames.ToList(), (int)_tab) { tooltip = "Where to look." };
            source.RegisterValueChangedCallback(_ => { _tab = (Tab)source.index; _page = 0; _cursor = ""; _cursors.Clear(); _selected = null; _result = new SearchResult(); _message = ""; if (IsOnline(_tab)) StartSearch(); else Rebuild(); });
            Toolbar.Insert(0, source);
            _toolbarRow = new VisualElement();
            _toolbarRow.AddToClassList("ages-row");
            Toolbar.Add(_toolbarRow);

            var split = new TwoPaneSplitView(1, 340, TwoPaneSplitViewOrientation.Horizontal);
            split.style.flexGrow = 1;
            _body = new VisualElement();
            _body.style.flexGrow = 1;
            _info = new Label();
            _info.AddToClassList("ages-muted");
            _body.Add(_info);
            var scroll = new ScrollView(ScrollViewMode.Vertical);
            scroll.style.flexGrow = 1;
            _grid = new VisualElement();
            _grid.style.flexDirection = FlexDirection.Row;
            _grid.style.flexWrap = Wrap.Wrap;
            scroll.Add(_grid);
            _body.Add(scroll);
            _pager = new VisualElement();
            _pager.AddToClassList("ages-row");
            _body.Add(_pager);
            split.Add(_body);
            _side = new ScrollView(ScrollViewMode.Vertical);
            split.Add(_side);
            content.Add(split);

            DownloadsWatcher.Changed -= OnWatcherChanged;
            DownloadsWatcher.Changed += OnWatcherChanged;
            Rebuild();
        }

        void OnDisable() { DownloadsWatcher.Changed -= OnWatcherChanged; _cts?.Cancel(); }

        void OnWatcherChanged() { if (_tab == Tab.Downloads) Rebuild(); }

        static bool IsOnline(Tab t) => t == Tab.PolyHaven || t == Tab.AmbientCg || t == Tab.Sketchfab;

        IAssetSource Source => _tab == Tab.PolyHaven ? AssetSources.PolyHaven : _tab == Tab.AmbientCg ? AssetSources.AmbientCg : _tab == Tab.Sketchfab ? AssetSources.Sketchfab : null;

        protected override string StatusText()
        {
            string where = s_tabNames[(int)_tab];
            return _message.Length > 0 ? $"{where} · {_message}" : where;
        }

        protected override void OnRefresh()
        {
            if (_tab == Tab.Library && !_busy && _grid != null) RefreshLibraryThumbnails();
        }

        // ---------------------------------------------------------------------------------------------------------- layout

        void Rebuild()
        {
            if (_grid == null) return;
            BuildToolbarRow();
            _grid.Clear();
            _pager.Clear();
            _info.text = "";
            switch (_tab)
            {
                case Tab.Library: BuildLibrary(); break;
                case Tab.Downloads: BuildDownloads(); break;
                case Tab.AssetStore: BuildAssetStore(); break;
                default: BuildOnline(); break;
            }
            BuildSide();
        }

        void BuildToolbarRow()
        {
            _toolbarRow.Clear();
            var src = Source;
            if (src == null) return;
            if (src.Kinds.Count > 1)
            {
                var kinds = src.Kinds.Select(k => k == AssetKind.Model ? "Models" : k == AssetKind.Material ? "Materials" : "HDRIs").ToList();
                if (!src.Kinds.Contains(_kind)) _kind = src.Kinds[0];
                var kd = new DropdownField(kinds, src.Kinds.ToList().IndexOf(_kind));
                kd.RegisterValueChangedCallback(_ => { _kind = src.Kinds[kd.index]; StartSearch(); });
                _toolbarRow.Add(kd);
            }
            else _kind = src.Kinds[0];
            if (_tab != Tab.Sketchfab)
            {
                var res = new DropdownField(new List<string> { "1k", "2k", "4k", "8k" }, Mathf.Max(0, new[] { "1k", "2k", "4k", "8k" }.ToList().IndexOf(_resolution)))
                    { tooltip = "Texture resolution to download. The nearest one the source has is used." };
                res.RegisterValueChangedCallback(e => _resolution = e.newValue);
                _toolbarRow.Add(res);
            }
            else
            {
                var lic = new DropdownField(new List<string> { "CC0 only", "Any CC-BY", "Any downloadable license" }, _sfLicence == "cc0" ? 0 : _sfLicence == "by" ? 1 : 2)
                    { tooltip = "Which licenses to list. CC0 needs no credit; CC-BY needs one (the Credits tool writes it)." };
                lic.RegisterValueChangedCallback(_ => { _sfLicence = lic.index == 0 ? "cc0" : lic.index == 1 ? "by" : ""; StartSearch(); });
                _toolbarRow.Add(lic);
            }
            _toolbarRow.Add(new Button(StartSearch) { text = "Search" });
        }

        // ---------------------------------------------------------------------------------------------------------- project library

        static string LibraryRoot => AssetImportService.LibraryRoot;

        /// <summary>Prefabs of set-up models, plus the material of each surface asset and each sky (assets that have no prefab).</summary>
        List<string> LibraryAssets()
        {
            if (!AssetDatabase.IsValidFolder(LibraryRoot)) return new List<string>();
            var all = AssetDatabase.FindAssets("t:Prefab t:Material", new[] { LibraryRoot }).Select(AssetDatabase.GUIDToAssetPath)
                .Where(p => !p.Contains("/" + AssetAutoSetup.SourceDir + "/")).ToList();
            var prefabFolders = new HashSet<string>(all.Where(p => p.EndsWith(".prefab")).Select(p => Path.GetDirectoryName(p).Replace('\\', '/')));
            return all.Where(p => p.EndsWith(".prefab") || p.EndsWith("_Sky.mat") || !prefabFolders.Contains(Path.GetDirectoryName(Path.GetDirectoryName(p)).Replace('\\', '/')))
                .Where(p => _query.Length == 0 || Path.GetFileNameWithoutExtension(p).IndexOf(_query, StringComparison.OrdinalIgnoreCase) >= 0 ||
                            (LicenceStore.FindForAsset(p)?.name ?? "").IndexOf(_query, StringComparison.OrdinalIgnoreCase) >= 0)
                .OrderBy(p => p, StringComparer.OrdinalIgnoreCase).ToList();
        }

        void BuildLibrary()
        {
            var all = LibraryAssets();
            _info.text = $"{all.Count} asset(s) in {LibraryRoot}";
            var records = LicenceStore.Load().records;
            int pages = Mathf.Max(1, Mathf.CeilToInt(all.Count / (float)PageSize));
            _page = Mathf.Clamp(_page, 0, pages - 1);
            if (all.Count == 0)
            {
                var empty = new Label("Nothing here yet. Pick Poly Haven, ambientCG or Sketchfab above, press Download and set up on an asset, and it appears here as a ready prefab.");
                empty.AddToClassList("ages-empty");
                _grid.Add(empty);
            }
            foreach (string path in all.Skip(_page * PageSize).Take(PageSize))
            {
                var rec = records.FirstOrDefault(r => r.Covers(path));
                var card = Card(Path.GetFileNameWithoutExtension(path), rec == null ? "no license record" : rec.licenceId, rec == null ? AgesStatus.Error : StatusOf(rec.Licence));
                var img = card.Q<Image>();
                img.userData = path;
                img.image = Preview(path);
                card.RegisterCallback<ClickEvent>(e =>
                {
                    _selectedLibrary = path;
                    var o = AssetDatabase.LoadMainAssetAtPath(path);
                    Selection.activeObject = o;
                    EditorGUIUtility.PingObject(o);
                    BuildSide();
                    if (e.clickCount == 2 && o is GameObject go) AddToScene(go);
                });
                _grid.Add(card);
            }
            Pager(pages);
        }

        void RefreshLibraryThumbnails()
        {
            foreach (var img in _grid.Query<Image>().ToList())
                if (img.userData is string path)
                {
                    var t = Preview(path);
                    if (t != null && img.image != t) img.image = t;
                }
        }

        static Texture Preview(string path)
        {
            var o = AssetDatabase.LoadMainAssetAtPath(path);
            return o == null ? null : AssetPreview.GetAssetPreview(o) ?? AssetPreview.GetMiniThumbnail(o);
        }

        static void AddToScene(GameObject prefab)
        {
            var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            var view = SceneView.lastActiveSceneView;
            if (view != null) go.transform.position = view.pivot;
            Undo.RegisterCreatedObjectUndo(go, "Add Asset To Scene");
            Selection.activeGameObject = go;
        }

        // ---------------------------------------------------------------------------------------------------------- online sources

        void BuildOnline()
        {
            var src = Source;
            if (_busy && _result.Items.Count == 0) _info.text = "Searching...";
            else if (_result.Error.Length > 0) _info.text = _result.Error;
            else if (_result.Items.Count == 0) _info.text = "Press Search, or Enter, to list " + src.DisplayName + ".";
            else _info.text = $"{(_result.Total > 0 ? _result.Total + " found" : _result.Items.Count + " shown")} on {src.DisplayName}";
            foreach (var a in _result.Items)
            {
                var asset = a;
                var info = LicenceCatalog.Get(a.LicenceId);
                var card = Card(a.Name, a.Author.Length > 0 ? a.Author + " · " + info.Id : info.Id, StatusOf(info));
                if (a.ThumbnailUrl.Length > 0) LoadThumbnail(card.Q<Image>(), a.ThumbnailUrl);
                if (_selected != null && _selected.Id == a.Id) card.AddToClassList("ages-selected");
                card.RegisterCallback<ClickEvent>(_ => { _selected = asset; Rebuild(); });
                _grid.Add(card);
            }
            _pager.Add(new Button(() => Step(-1)) { text = "Previous" }.With(b => b.SetEnabled(_page > 0 && !_busy)));
            _pager.Add(new Label($"Page {_page + 1}"));
            _pager.Add(new Button(() => Step(1)) { text = "Next" }.With(b => b.SetEnabled(_result.HasMore && !_busy)));
        }

        void Step(int delta)
        {
            if (_tab == Tab.Sketchfab)
            {
                if (delta > 0) { _cursors.Push(_cursor); _cursor = _result.NextCursor; }
                else if (_cursors.Count > 0) _cursor = _cursors.Pop();
            }
            _page = Mathf.Max(0, _page + delta);
            RunSearch();
        }

        void StartSearch()
        {
            if (!IsOnline(_tab)) return;
            _page = 0; _cursor = ""; _cursors.Clear(); _selected = null;
            RunSearch();
        }

        async void RunSearch()
        {
            var src = Source;
            if (src == null) return;
            _cts?.Cancel();
            _cts = new CancellationTokenSource();
            var token = _cts.Token;
            _busy = true;
            Rebuild();
            var q = new SearchQuery { Text = _query, Kind = _kind, Page = _page, PageSize = PageSize, Cursor = _cursor, LicenceFilter = _sfLicence };
            try
            {
                var r = await src.Search(q, token);
                if (token.IsCancellationRequested) return;
                _result = r;
            }
            catch (OperationCanceledException) { return; }
            catch (Exception e) { _result = new SearchResult { Error = "Search failed: " + e.GetBaseException().Message }; }
            _busy = false;
            Rebuild();
        }

        // ---------------------------------------------------------------------------------------------------------- Downloads and Asset Store

        void BuildDownloads()
        {
            var on = new Toggle("Watch the folder") { value = DownloadsWatcher.Enabled,
                tooltip = "Look for new downloads in the folder below. Off until you turn it on; only files saved after that are listed." };
            on.RegisterValueChangedCallback(e => { DownloadsWatcher.Enabled = e.newValue; });
            _grid.Add(on);
            var folder = new TextField("Folder") { value = DownloadsWatcher.Folder, isDelayed = true };
            folder.RegisterValueChangedCallback(e => DownloadsWatcher.Folder = e.newValue);
            _grid.Add(folder);
            var auto = new Toggle("Import automatically") { value = DownloadsWatcher.AutoImport, tooltip = "Set each finished download up as soon as it appears." };
            auto.RegisterValueChangedCallback(e => DownloadsWatcher.AutoImport = e.newValue);
            _grid.Add(auto);
            var ids = LicenceCatalog.Ids.ToList();
            var lic = new DropdownField("License when unknown", ids, Mathf.Max(0, ids.IndexOf(DownloadsWatcher.DefaultLicence)))
                { tooltip = "Megascans exports get the Fab license. Anything else gets this license; Unknown makes the Credits window ask." };
            lic.RegisterValueChangedCallback(e => DownloadsWatcher.DefaultLicence = e.newValue);
            _grid.Add(lic);
            var how = new Label("Fab has no public API, so download in your browser as usual, to this folder. Zips, FBX, GLB, OBJ and texture files are picked up here. Nothing is read from your Fab or Epic account.");
            how.AddToClassList("ages-muted");
            how.style.whiteSpace = WhiteSpace.Normal;
            _grid.Add(how);
            _grid.Add(new Button(() => { DownloadsWatcher.Poll(DownloadsWatcher.Folder, DateTime.UtcNow); DownloadsWatcher.Poll(DownloadsWatcher.Folder, DateTime.UtcNow); Rebuild(); }) { text = "Look now" });

            if (DownloadsWatcher.Pending.Count == 0)
            {
                var empty = new Label(DownloadsWatcher.Enabled ? "No new downloads yet." : "Turn on Watch the folder, then download something.");
                empty.AddToClassList("ages-empty");
                _grid.Add(empty);
            }
            foreach (var p in DownloadsWatcher.Pending.ToList())
            {
                var pending = p;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.style.width = Length.Percent(100);
                var name = new Label($"{p.Name}  ({p.Bytes / 1048576f:0.#} MiB){(p.Megascans ? "  Megascans" : "")}");
                name.AddToClassList("ages-grow");
                row.Add(name);
                row.Add(new Button(() => Report(DownloadsWatcher.Import(pending))) { text = "Import and set up" });
                row.Add(new Button(() => DownloadsWatcher.Ignore(pending)) { text = "Ignore" });
                _grid.Add(row);
            }
        }

        void BuildAssetStore()
        {
            string root = AssetStoreCache.DefaultFolder();
            var open = new Button(AssetStoreCache.OpenMyAssets) { text = "Open Package Manager (My Assets)" };
            _grid.Add(open);
            var how = new Label("Unity has no scripting call that lists your purchases. Download an asset in the Package Manager's My Assets view; it lands in the cache folder below and is listed here, ready to import with a license record.");
            how.AddToClassList("ages-muted");
            how.style.whiteSpace = WhiteSpace.Normal;
            _grid.Add(how);
            var list = AssetStoreCache.List(root).Where(e => _query.Length == 0 || e.Name.IndexOf(_query, StringComparison.OrdinalIgnoreCase) >= 0).ToList();
            _info.text = $"{list.Count} downloaded package(s) in {root}";
            if (list.Count == 0)
            {
                var empty = new Label("Nothing downloaded yet.");
                empty.AddToClassList("ages-empty");
                _grid.Add(empty);
            }
            foreach (var e in list.Take(200))
            {
                var entry = e;
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.style.width = Length.Percent(100);
                var name = new Label($"{e.Name}  ·  {e.Publisher}  ({e.Bytes / 1048576f:0.#} MiB)");
                name.AddToClassList("ages-grow");
                row.Add(name);
                row.Add(new Button(() => { var rec = AssetStoreCache.Import(entry); _message = $"Imported {entry.Name}. License record: {rec.licenceId}."; Rebuild(); }) { text = "Import" });
                _grid.Add(row);
            }
        }

        // ---------------------------------------------------------------------------------------------------------- side panel

        void BuildSide()
        {
            _side.Clear();
            var sel = _selected;
            if (IsOnline(_tab) && sel != null)
            {
                var sec = new AgesSection("Selected", "Ages.AssetFetch.Selected");
                var title = new Label(sel.Name);
                title.style.unityFontStyleAndWeight = FontStyle.Bold;
                sec.Add(title);
                if (sel.Author.Length > 0) sec.Add(Link("by " + sel.Author, sel.AuthorUrl));
                var lic = LicenceCatalog.Get(sel.LicenceId);
                var chip = new StatusChip(StatusOf(lic), lic.Name);
                sec.Add(chip);
                var commercial = LicenceStore.Load().settings.commercialGame;
                var note = new Label(lic.NonCommercial && commercial ? "Not allowed in a paid game." : lic.RequiresCredit ? "Needs a credit. The Credits tool writes it." : lic.Known ? "No credit needed." : "License unknown: check the page.");
                note.AddToClassList("ages-muted");
                sec.Add(note);
                if (sel.SizeMeters != Vector3.zero) sec.Add(Muted($"Real size {sel.SizeMeters.x:0.##} × {sel.SizeMeters.y:0.##} × {sel.SizeMeters.z:0.##} m"));
                if (sel.Tags.Count > 0) sec.Add(Muted(string.Join(", ", sel.Tags.Take(10))));
                sec.Add(Link("Open the page", sel.PageUrl));
                var go = new Button(ImportSelected) { text = _busy ? "Working..." : "Download and set up" };
                go.AddToClassList("ages-primary");
                go.SetEnabled(!_busy);
                sec.Add(go);
                if (Source.NeedsToken && !TokenStore.Has(Source.Id))
                    sec.Add(Muted("No " + Source.DisplayName + " token on this PC, so the download will be skipped. Add one under Accounts."));
                _side.Add(sec);
            }
            else if (_tab == Tab.Library && _selectedLibrary != null)
            {
                var sec = new AgesSection("Selected", "Ages.AssetFetch.Selected");
                sec.Add(new Label(Path.GetFileNameWithoutExtension(_selectedLibrary)));
                var rec = LicenceStore.FindForAsset(_selectedLibrary);
                sec.Add(Muted(rec == null ? "No license record." : $"{rec.licenceId} · {rec.source} · {rec.author}"));
                var o = AssetDatabase.LoadMainAssetAtPath(_selectedLibrary);
                if (o is GameObject prefab) sec.Add(new Button(() => AddToScene(prefab)) { text = "Add to scene" });
                sec.Add(new Button(() => LicenceWindow.Open()) { text = "Open license record" });
                _side.Add(sec);
            }
            else
            {
                var hint = new Label(IsOnline(_tab) ? "Pick an asset on the left." : _tab == Tab.Library ? "Click an asset to select it. Double-click a prefab to add it to the scene." : "");
                hint.AddToClassList("ages-empty");
                _side.Add(hint);
            }

            _side.Add(OptionsSection());
            _side.Add(AccountsSection());
        }

        VisualElement OptionsSection()
        {
            var sec = new AgesSection("Setup", "Ages.AssetFetch.Setup", open: false);
            void Save() => _opts.Save();
            Toggle T(string label, bool v, Action<bool> set, string tip) { var t = new Toggle(label) { value = v, tooltip = tip }; t.RegisterValueChangedCallback(e => { set(e.newValue); Save(); }); return t; }
            sec.Add(T("Real-world scale", _opts.realWorldScale, v => _opts.realWorldScale = v, "Scale to the size the source states, or fix a model exported in cm or inches."));
            sec.Add(T("Bottom pivot", _opts.bottomPivot, v => _opts.bottomPivot = v, "Pivot at the center of the bottom."));
            sec.Add(T("Pack mask map", _opts.packMaskMap, v => _opts.packMaskMap = v, "Pack metal, occlusion and roughness into one URP mask map."));
            sec.Add(T("Two-sided for foliage and fabric", _opts.autoTwoSided, v => _opts.autoTwoSided = v, "Cull off for leaves, cloth and cut-out materials."));
            sec.Add(T("LODs", _opts.lods, v => _opts.lods = v, "Make LOD1 and LOD2 for models with enough triangles."));
            sec.Add(T("Rigidbody and mass", _opts.physics, v => _opts.physics = v, "Mass from size and material, for props, tools and vehicles."));
            var col = new EnumField("Colliders", _opts.colliders);
            col.RegisterValueChangedCallback(e => { _opts.colliders = (ColliderMode)e.newValue; Save(); });
            sec.Add(col);
            var vg = new EnumField("Virtual geometry", _opts.virtualGeometry) { tooltip = "Auto turns it on for large static models. It replaces LODs for that model." };
            vg.RegisterValueChangedCallback(e => { _opts.virtualGeometry = (VirtualGeometryMode)e.newValue; Save(); });
            sec.Add(vg);
            sec.Add(T("Pick the category automatically", _opts.autoCategory, v => { _opts.autoCategory = v; BuildSide(); }, "From the name, tags and size."));
            if (!_opts.autoCategory)
            {
                var cat = new EnumField("Category", _opts.category);
                cat.RegisterValueChangedCallback(e => { _opts.category = (AssetCategory)e.newValue; Save(); });
                sec.Add(cat);
            }
            return sec;
        }

        VisualElement AccountsSection()
        {
            var sec = new AgesSection("Accounts and terms", "Ages.AssetFetch.Accounts", open: false);
            sec.Add(Muted("Tokens are kept in this user's editor preferences on this PC only: never in the project, never in a log."));
            var token = new TextField("Sketchfab token") { isPasswordField = true, value = "", tooltip = "Sketchfab > Settings > Password & API > API token. Used only to download models your account may download." };
            sec.Add(token);
            var scheme = new DropdownField("Sent as", new List<string> { "Token", "Bearer" }, TokenStore.Scheme("sketchfab") == "Bearer" ? 1 : 0)
                { tooltip = "Token for a personal API token; Bearer for an OAuth access token." };
            scheme.RegisterValueChangedCallback(e => TokenStore.SetScheme("sketchfab", e.newValue));
            sec.Add(scheme);
            var state = Muted(TokenStore.Has("sketchfab") ? "A token is saved on this PC." : "No token saved. Sketchfab downloads are skipped.");
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => { if (token.value.Trim().Length > 0) { TokenStore.Set("sketchfab", token.value); token.value = ""; state.text = "A token is saved on this PC."; BuildSide(); } }) { text = "Save token" });
            row.Add(new Button(() => { TokenStore.Forget("sketchfab"); state.text = "No token saved. Sketchfab downloads are skipped."; BuildSide(); }) { text = "Forget token" });
            sec.Add(row);
            sec.Add(state);
            foreach (var s in AssetSources.Online) sec.Add(Link(s.DisplayName + " terms", s.TermsUrl));
            sec.Add(Muted("Poly Haven asks that products using its live API credit it; the credits file does."));
            return sec;
        }

        // ---------------------------------------------------------------------------------------------------------- import

        async void ImportSelected()
        {
            var asset = _selected;
            var src = Source;
            if (asset == null || src == null || _busy) return;
            _busy = true;
            BuildSide();
            int progressId = Progress.Start("Asset Fetch: " + asset.Name);
            try
            {
                string folder = AssetImportService.FolderFor(asset);
                AgesPaths.Ensure(folder);
                var fetched = await AssetImportService.Download(src, asset, folder, new FetchOptions { Resolution = _resolution },
                    p => { }, CancellationToken.None);
                Progress.Report(progressId, 0.7f, "Setting up");
                AssetDatabase.Refresh();
                Report(AssetImportService.Finish(src, asset, folder, fetched, _opts));
            }
            catch (Exception e) { _message = "Failed: " + e.GetBaseException().Message; Debug.LogWarning("[AGES Asset Fetch] " + _message); }
            finally { Progress.Remove(progressId); _busy = false; Rebuild(); }
        }

        void Report(ImportOutcome o)
        {
            _message = o.Message;
            if (o.Skipped) { ShowNotification(new GUIContent("Skipped: " + o.Message)); Debug.Log("[AGES Asset Fetch] Skipped: " + o.Message); return; }
            if (o.Setup != null)
                foreach (string n in o.Setup.Notes) Debug.Log("[AGES Asset Fetch] " + n);
            if (o.Setup != null)
                foreach (string w in o.Setup.Warnings) Debug.LogWarning("[AGES Asset Fetch] " + w);
            ShowNotification(new GUIContent(o.Message));
            if (o.Ok && o.Setup.MainAssetPath.Length > 0)
            {
                var obj = AssetDatabase.LoadMainAssetAtPath(o.Setup.MainAssetPath);
                Selection.activeObject = obj;
                EditorGUIUtility.PingObject(obj);
            }
        }

        // ---------------------------------------------------------------------------------------------------------- small pieces

        static AgesStatus StatusOf(LicenceInfo l) =>
            !l.Known || l.NonCommercial ? AgesStatus.Error : l.RequiresCredit || l.NoDerivatives || l.ShareAlike ? AgesStatus.Warn : AgesStatus.Ok;

        VisualElement Card(string title, string subtitle, AgesStatus status)
        {
            var card = new VisualElement();
            card.AddToClassList("ages-card");
            card.style.width = 150;
            card.style.marginLeft = card.style.marginRight = card.style.marginTop = card.style.marginBottom = 4;
            var img = new Image { scaleMode = ScaleMode.ScaleToFit };
            img.style.width = 134;
            img.style.height = 100;
            card.Add(img);
            var t = new Label(title);
            t.AddToClassList("ages-ellipsis");
            t.tooltip = title;
            card.Add(t);
            var s = new Label(subtitle);
            s.AddToClassList("ages-muted");
            s.AddToClassList("ages-ellipsis");
            s.tooltip = subtitle;
            card.Add(s);
            card.Add(new StatusChip(status, status == AgesStatus.Ok ? "ok" : status == AgesStatus.Warn ? "credit/terms" : "check"));
            return card;
        }

        void Pager(int pages)
        {
            _pager.Add(new Button(() => { _page--; Rebuild(); }) { text = "Previous" }.With(b => b.SetEnabled(_page > 0)));
            _pager.Add(new Label($"Page {_page + 1} of {pages}"));
            _pager.Add(new Button(() => { _page++; Rebuild(); }) { text = "Next" }.With(b => b.SetEnabled(_page < pages - 1)));
        }

        static Label Muted(string text)
        {
            var l = new Label(text);
            l.AddToClassList("ages-muted");
            l.style.whiteSpace = WhiteSpace.Normal;
            return l;
        }

        static Button Link(string text, string url)
        {
            var b = new Button(() => { if (!string.IsNullOrEmpty(url)) Application.OpenURL(url); }) { text = text };
            b.SetEnabled(!string.IsNullOrEmpty(url));
            return b;
        }

        async void LoadThumbnail(Image img, string url)
        {
            var tex = await ThumbnailCache.Load(url);
            if (tex != null && img.panel != null) img.image = tex;
        }
    }

    static class ElementExtensions
    {
        public static T With<T>(this T e, Action<T> a) { a(e); return e; }
    }

    /// <summary>Thumbnails of remote assets: downloaded once, kept in Library/AgesAssetFetch (not in the project's assets).</summary>
    static class ThumbnailCache
    {
        static readonly Dictionary<string, Texture2D> s_memory = new Dictionary<string, Texture2D>();
        static readonly SemaphoreSlim s_gate = new SemaphoreSlim(4);

        public static async Task<Texture2D> Load(string url)
        {
            if (s_memory.TryGetValue(url, out var cached) && cached != null) return cached;
            string dir = Path.Combine(Path.GetDirectoryName(Application.dataPath), "Library", "AgesAssetFetch", "thumbs");
            string file = Path.Combine(dir, Math.Abs((long)url.GetHashCode()).ToString("x") + "_" + url.Length + ".img");
            byte[] bytes = null;
            if (File.Exists(file)) bytes = File.ReadAllBytes(file);
            else
            {
                await s_gate.WaitAsync();
                try
                {
                    bytes = await AgesHttp.Current.GetBytes(url, null, CancellationToken.None);
                    Directory.CreateDirectory(dir);
                    File.WriteAllBytes(file, bytes);
                }
                catch (Exception) { return null; }
                finally { s_gate.Release(); }
            }
            var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false) { hideFlags = HideFlags.HideAndDontSave };
            if (!ImageConversion.LoadImage(tex, bytes)) { Object.DestroyImmediate(tex); return null; }
            s_memory[url] = tex;
            return tex;
        }
    }
}

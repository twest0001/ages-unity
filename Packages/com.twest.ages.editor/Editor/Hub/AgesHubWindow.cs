// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.EditorTools;
using UnityEditor;
using UnityEditor.ShortcutManagement;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using UpmPackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Ages.EditorKit
{
    /// <summary>
    /// Window > AGES > Hub: licence acceptance, hot-swap controls, every installed AGES
    /// package with its native libraries (version, generation, swap status) and tools,
    /// and the native log.
    /// </summary>
    [AgesCapture(980, 760, Name = "hub")]
    public sealed class AgesHubWindow : AgesWindow
    {
        public sealed class Tool
        {
            public string Name, Description;
            public int Order;
            public MethodInfo Method;
        }

        public sealed class SystemEntry
        {
            public string Package, DisplayName, Version, ResolvedPath;
            public List<string> Libraries = new List<string>();
            public List<Tool> Tools = new List<Tool>();
        }

        protected override string DocsUrl => $"Packages/{AgesStyles.PackageName}/Documentation~/index.md";
        protected override int RefreshMs => 500;

        readonly List<NativeLibraryStatus> _libs = new List<NativeLibraryStatus>();
        readonly List<(SystemEntry entry, VisualElement row)> _rows = new List<(SystemEntry, VisualElement)>();
        StatusChip _licence, _loader;
        Button _accept;
        Toggle _watch;
        AgesSystemsView _systems;

        [MenuItem("Window/AGES/Hub", false, 0)]
        [AgesTool(AgesStyles.PackageName, "Hub", Order = -100)]
        public static AgesHubWindow Open()
        {
            var w = GetWindow<AgesHubWindow>();
            w.titleContent = new GUIContent("AGES Hub");
            w.minSize = new Vector2(520, 420);
            return w;
        }

        [Shortcut("AGES/Open Hub", KeyCode.H, ShortcutModifiers.Shift | ShortcutModifiers.Alt)]
        static void OpenShortcut() => Open();

        [Shortcut("AGES/Swap Now")]
        static void SwapShortcut() => EditorApplication.ExecuteMenuItem("Tools/AGES/Swap Now");

        void OnEnable() => titleContent = new GUIContent("AGES Hub");

        protected override void BuildContent(VisualElement content)
        {
            AddSearch(Toolbar, Filter).style.marginLeft = StyleKeyword.Auto;
            var scroll = new ScrollView();
            scroll.AddToClassList("ages-grow");
            content.Add(scroll);

            // Project setup: what a new project still needs, in one click.
            var steps = AgesProjectSetup.Pending();
            if (steps.Count > 0)
            {
                var setup = new AgesCard("Project setup");
                foreach (var step in steps)
                {
                    var line = new Label($"{step.Name}: {step.Detail}");
                    line.AddToClassList("ages-hub__notice");
                    setup.Add(line);
                }
                Button go = null;
                go = new Button(() =>
                {
                    bool vulkan = AgesGraphics.IsOpenGL && Application.platform == RuntimePlatform.LinuxEditor;
                    AgesProjectSetup.Run();
                    if (vulkan) AgesGraphicsSetup.UseVulkanOnLinux();
                    go.text = "Done";
                    go.SetEnabled(false);
                })
                {
                    text = "Set up project",
                    tooltip = "Applies every step above in one go (one Undo step). Renderer features are also added on their own when a scene needs them.",
                };
                setup.Add(go);
                scroll.Add(setup);
            }

            // Licence:the EULA acceptance step of ARCHITECTURE section 1a.
            var licence = new AgesCard("Licence");
            var notice = new Label(AgesLicense.ForkNotice);
            notice.AddToClassList("ages-hub__notice");
            licence.Add(notice);
            var lrow = new VisualElement();
            lrow.AddToClassList("ages-row");
            lrow.style.flexWrap = Wrap.Wrap;
            _licence = new StatusChip();
            lrow.Add(_licence);
            _accept = new Button(() => AboutWindow.Open()) { tooltip = "Read the fork notice, royalties, credits and the EULA, and record acceptance for this project." };
            lrow.Add(_accept);
            var gate = new Toggle("Block player builds until accepted") { value = AgesLicenseGate.blockBuildsUntilAccepted };
            gate.RegisterValueChangedCallback(e => AgesLicenseGate.blockBuildsUntilAccepted = e.newValue);
            gate.style.marginLeft = 12;
            lrow.Add(gate);
            licence.Add(lrow);
            scroll.Add(licence);

            // Hot-swap.
            var swap = new AgesCard("Hot-swap");
            var srow = new VisualElement();
            srow.AddToClassList("ages-row");
            srow.AddToClassList("ages-wrap");
            _loader = new StatusChip();
            srow.Add(_loader);
            _watch = new Toggle("Watch native/out for new builds") { value = HotSwapWatcher.Enabled };
            _watch.RegisterValueChangedCallback(e => HotSwapWatcher.Enabled = e.newValue);
            srow.Add(_watch);
            var preset = new DropdownField("Preset", Presets(), SystemPaths.Preset) { tooltip = "native/out/<preset>/ is where dev builds are watched." };
            preset.RegisterValueChangedCallback(e => SystemPaths.Preset = e.newValue);
            preset.style.minWidth = 200;
            srow.Add(preset);
            srow.Add(new Button(() => EditorApplication.ExecuteMenuItem("Tools/AGES/Swap Now")) { text = "Swap all now", tooltip = "Shortcut: AGES/Swap Now" });
            srow.Add(new Button(SwapHistoryWindow.Open) { text = "Swap history" });
            srow.Add(new Button(() => NativePluginSettings.Configure()) { text = "Configure plugins", tooltip = "Fix import settings of the packaged binaries." });
            swap.Add(srow);
            scroll.Add(swap);

            // Systems.
            var systems = new AgesSection("Installed systems", "hub-systems");
            scroll.Add(systems);
            var entries = DiscoverSystems();
            if (entries.Count == 0)
            {
                var empty = new Label("No AGES systems are installed yet. Pick one under Available systems below.");
                empty.AddToClassList("ages-empty");
                systems.Add(empty);
            }
            foreach (var e in entries)
            {
                var row = SystemRow(e);
                _rows.Add((e, row));
                systems.Add(row);
            }

            // Available systems: every package in the shipped catalog, one click to install with its dependencies.
            var available = new AgesSection("Available systems", "hub-available");
            try
            {
                _systems = new AgesSystemsView(AgesCatalog.LoadShipped(), AgesInstaller.ReadInstalled, AgesPackageSource.Detect(),
                    Path.GetFullPath(Path.Combine(Application.dataPath, "..", "Packages")));
                available.Add(_systems);
            }
            catch (Exception e)
            {
                var err = new Label("The system catalog could not be read: " + e.Message);
                err.AddToClassList("ages-empty");
                available.Add(err);
            }
            scroll.Add(available);

            var log = new AgesSection("Native log", "hub-log");
            var view = new LogView();
            view.style.height = 220;
            log.Add(view);
            scroll.Add(log);
        }

        VisualElement SystemRow(SystemEntry e)
        {
            var card = new AgesCard();
            var row = new VisualElement();
            row.AddToClassList("ages-hub__system");
            var main = new VisualElement();
            main.AddToClassList("ages-hub__system-main");
            var name = new Label(e.DisplayName);
            name.AddToClassList("ages-hub__system-name");
            main.Add(name);
            var id = new Label($"{e.Package} {e.Version}");
            id.AddToClassList("ages-muted");
            main.Add(id);
            foreach (string lib in e.Libraries)
            {
                var s = new NativeLibraryStatus(lib, e.Package);
                s.AddToClassList("ages-hub__lib");
                _libs.Add(s);
                main.Add(s);
            }
            var tools = new VisualElement();
            tools.AddToClassList("ages-hub__tools");
            foreach (var t in e.Tools)
            {
                var tool = t;
                tools.Add(new Button(() => Run(tool)) { text = tool.Name, tooltip = tool.Description ?? tool.Name });
            }
            if (e.Tools.Count == 0)
            {
                var none = new Label("No editor tools registered.");
                none.AddToClassList("ages-muted");
                tools.Add(none);
            }
            main.Add(tools);
            var presets = new AgesPresetBar(e.Package);
            if (presets.Count > 0) main.Add(presets);
            row.Add(main);
            var docs = new Button(() => AgesDocs.Open(e.Package, "index")) { text = "?", tooltip = "Package documentation" };
            docs.AddToClassList("ages-icon-button");
            row.Add(docs);
            card.Add(row);
            return card;
        }

        static void Run(Tool t)
        {
            try { t.Method.Invoke(null, null); }
            catch (TargetInvocationException e) { Debug.LogException(e.InnerException ?? e); }
        }

        void Filter(string q)
        {
            foreach (var (entry, row) in _rows)
            {
                bool show = string.IsNullOrEmpty(q) ||
                            entry.DisplayName.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0 ||
                            entry.Package.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0 ||
                            entry.Libraries.Any(l => l.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0) ||
                            entry.Tools.Any(t => t.Name.IndexOf(q, StringComparison.OrdinalIgnoreCase) >= 0);
                row.style.display = show ? DisplayStyle.Flex : DisplayStyle.None;
            }
        }

        protected override void OnRefresh()
        {
            if (_licence == null) return;
            bool accepted = AgesLicense.Accepted;
            _licence.Set(accepted ? AgesStatus.Ok : AgesStatus.Warn,
                accepted ? "EULA accepted for this project" : "EULA not accepted",
                accepted ? "Player builds are allowed." : AgesLicenseGate.blockBuildsUntilAccepted ? AgesLicenseGate.Refusal : "Builds only log a notice.");
            _accept.text = accepted ? "Review license…" : "Review and accept…";
            _accept.EnableInClassList("ages-primary", !accepted);
            _loader.Set(AgesHost.IsReady ? AgesStatus.Ok : AgesStatus.Off, AgesHost.IsReady ? "Loader ready" : "Loader not started",
                AgesHost.IsReady ? $"Staging: {AgesHost.StagingDirectory}" : "The loader starts when the first system library is opened.");
            _watch.SetValueWithoutNotify(HotSwapWatcher.Enabled);
            foreach (var l in _libs) l.Refresh();
            _systems?.Refresh();
        }

        protected override string StatusText()
        {
            int loaded = SystemHandle.All.Count(h => h.IsAttached);
            return $"{base.StatusText()} · {_rows.Count} packages · {loaded} libraries loaded · {HotSwap.History.Count} swaps this session";
        }

        static List<string> Presets()
        {
            var list = new List<string> { SystemPaths.Preset };
            string outDir = Path.Combine(SystemPaths.ProjectRoot, "native", "out");
            if (Directory.Exists(outDir))
                list.AddRange(Directory.GetDirectories(outDir).Select(Path.GetFileName).Where(n => n != "gen"));
            return list.Distinct().OrderBy(n => n).ToList();
        }

        /// <summary>Installed AGES packages with their libraries and tools. Public for tests.</summary>
        public static List<SystemEntry> DiscoverSystems()
        {
            var result = new List<SystemEntry>();
            var byPackage = new Dictionary<string, SystemEntry>();
            foreach (var p in UpmPackageInfo.GetAllRegisteredPackages())
            {
                if (!p.name.StartsWith("com.twest.ages") && p.name != "com.twest.virtualgeometry") continue;
                var e = new SystemEntry { Package = p.name, DisplayName = p.displayName, Version = p.version, ResolvedPath = p.resolvedPath };
                e.Libraries.AddRange(Libraries(p.resolvedPath));
                byPackage[p.name] = e;
                result.Add(e);
            }

            var seen = new HashSet<MethodInfo>();
            foreach (var m in TypeCache.GetMethodsWithAttribute<AgesToolAttribute>())
            {
                if (!m.IsStatic || m.GetParameters().Length != 0) continue;
                var a = m.GetCustomAttribute<AgesToolAttribute>();
                if (!byPackage.TryGetValue(a.Package, out var e)) continue;
                e.Tools.Add(new Tool { Name = a.Name, Description = a.Description, Order = a.Order, Method = m });
                seen.Add(m);
            }
            // Tools that only have a menu item: windows and commands under Window/AGES or Tools/AGES.
            foreach (var m in TypeCache.GetMethodsWithAttribute<MenuItem>())
            {
                if (seen.Contains(m) || !m.IsStatic || m.GetParameters().Length != 0) continue;
                var mi = m.GetCustomAttributes<MenuItem>().FirstOrDefault(x => !x.validate);
                if (mi == null) continue;
                string path = mi.menuItem;
                if (!path.StartsWith("Window/AGES/") && !path.StartsWith("Tools/AGES/")) continue;
                var pkg = UpmPackageInfo.FindForAssembly(m.DeclaringType.Assembly);
                if (pkg == null || !byPackage.TryGetValue(pkg.name, out var e)) continue;
                string name = path.Substring(path.LastIndexOf('/') + 1).TrimEnd('.', '…').Trim();
                int hotkey = name.LastIndexOfAny(new[] { '%', '#', '&', '_' });
                if (hotkey > 0 && name[hotkey - 1] == ' ') name = name.Substring(0, hotkey - 1);
                if (e.Tools.Any(t => t.Name == name)) continue;
                e.Tools.Add(new Tool { Name = name, Description = path, Order = path.StartsWith("Window/") ? 0 : 100, Method = m });
            }
            foreach (var e in result) e.Tools.Sort((a, b) => a.Order != b.Order ? a.Order.CompareTo(b.Order) : string.CompareOrdinal(a.Name, b.Name));
            return result.OrderBy(e => e.Package == "com.twest.ages" ? 0 : e.Package == AgesStyles.PackageName ? 1 : 2).ThenBy(e => e.DisplayName).ToList();
        }

        static IEnumerable<string> Libraries(string packagePath)
        {
            string plugins = Path.Combine(packagePath, "Plugins");
            if (!Directory.Exists(plugins)) yield break;
            bool windows = Application.platform == RuntimePlatform.WindowsEditor;
            string pattern = windows ? "ages_*.dll" : "libages_*.so";
            var names = new SortedSet<string>();
            foreach (string f in Directory.GetFiles(plugins, pattern, SearchOption.AllDirectories))
            {
                string n = Path.GetFileNameWithoutExtension(f);
                if (n.StartsWith("lib")) n = n.Substring(3);
                n = n.Substring("ages_".Length);
                if (n != "loader") names.Add(n);
            }
            foreach (string n in names) yield return n;
        }
    }
}

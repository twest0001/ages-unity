# AGES editor UX: house style for every Unity package

*Applies to every `com.twest.ages.*` Unity package. Related: `docs/ARCHITECTURE.md` (§1a, §3, §5) and the system designs under `docs/systems/<sys>/DESIGN.md`. Per-system layouts are in `docs/systems/<sys>/EDITOR.md`. Shared code: `Packages/com.twest.ages.editor` (our own code, MIT).*

The bar: every AGES system comes with **editor tools that feel like part of Unity**, not bare inspectors. A Unity user should find each tool where they'd look for a built-in one (Window menu, Create menu, Inspector, Scene view, Project window), use it with the mouse and keyboard they already know, undo anything, and never be stopped by a modal box.

## 0. Rules at a glance

| # | Rule | Check |
|---|---|---|
| 1 | **UI Toolkit** (UXML + USS) for every window, inspector and drawer. IMGUI only inside `IMGUIContainer` for Handles-adjacent previews or an API that has no UI Toolkit form. | grep `OnGUI` in `Editor/` (allowed: `OnSceneGUI`, `OnPreviewGUI`, `PropertyDrawer.OnGUI` fallback) |
| 2 | Every window and inspector **loads the shared AGES stylesheet** (`AgesStyles.Apply`) and uses Unity's theme variables, so it follows **light and dark** themes with no per-theme code. No hard-coded colours outside `--ages-*` variables. | screenshot in both skins |
| 3 | **Node graphs use Graph Toolkit** (built-in module in 6000.7, `Unity.GraphToolkit.Editor` public API only): procedural graphs, state machines (State Machine API), audio graphs, ability flows where useful. Never GraphView, never `com.unity.graphtoolkit` in the manifest. | grep `Experimental.GraphView` |
| 4 | **Every ScriptableObject and component gets a custom UI Toolkit inspector** (`AgesInspector`) or, for small types, property drawers on its fields. No public authoring type ships with the default inspector. | `AgesEditorAudit` (§12) |
| 5 | **Scene view**: overlays (`Overlay`), gizmos (`DrawGizmo`/`OnDrawGizmosSelected`) and handles (`Handles`, `EditorTool`) for anything with a position, volume or direction. | sample scene |
| 6 | **Menus** follow §3: windows under `Window/AGES/…`, commands under `Tools/AGES/…`, assets under `Assets/Create/AGES/…`, objects under `GameObject/AGES/…`, components under `Component/AGES/…`. | `AGES hub` lists them |
| 7 | **Project window icons** for every asset type and component (`[Icon]`), readable on both skins. | Project window |
| 8 | **Drag and drop** wherever a field takes an asset or object: object fields, lists (drop many at once), graph canvases (drop an asset → node), Scene view (drop an asset → component on a new GameObject). | manual |
| 9 | **Undo/Redo for every change**, prefab overrides recorded, **multi-object editing** on (`[CanEditMultipleObjects]`). Edits go through `SerializedObject` / `SerializedProperty`, or `AgesUndo` for direct writes. | §6 test |
| 10 | **Live debugging in Play mode**: each system has at least one debugger window that shows live state, timings and the library's hot-swap status, refreshed on a schedule, never per `OnGUI`. | Play mode |
| 11 | **Validation inline with a fix button**: problems show where they are (field, list row, graph node) and in the window's issue list, each with a one-click fix when one exists. No validation by `Debug.LogError` alone. | §8 |
| 12 | **Search** in every list longer than a screen (`ToolbarSearchField`), plus Unity Search providers for system assets where it helps. | |
| 13 | **Keyboard shortcuts** through the Shortcut Manager (`[Shortcut]`, rebindable), plus F1 = docs and F5 = refresh in every AGES window. | Shortcuts window |
| 14 | **A docs link in each window and inspector** (`?` button in the header, `[HelpURL]` on types). | |
| 15 | **No blocking modal dialogs.** No `EditorUtility.DisplayDialog`, `DisplayProgressBar`, or modal `ShowModal*`. Use inline confirmation, notifications (`ShowNotification`), `Progress` (background task UI) and cancellable work. | grep |
| 16 | **Editor code only in Editor assemblies** (`includePlatforms: ["Editor"]`). Runtime assemblies never reference `UnityEditor` or `Unity.GraphToolkit.Editor`, except code inside `#if UNITY_EDITOR` that only feeds debug views. | player build |
| 17 | **No Unreal trademarks** in names or UI (ARCHITECTURE §1a); only the fork notice and credits mention Unreal. | grep |
| 18 | **Fork disclosure in every window**: `AgesWindow` shows "Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games." (`AgesCore.ForkDisclosure`) in a line under the header; custom windows built outside `AgesWindow` add the same line. Window > AGES > About (also Window > AGES > About) shows the full notice (Unreal Engine EULA section 7). | `scripts/release_check.sh` |

## 1. The shared package: `com.twest.ages.editor`

Every AGES package with editor tools depends on it (`"com.twest.ages.editor": "0.1.0"` in `package.json`) and references `Ages.EditorKit` from its Editor asmdef and `Ages.EditorKit.Runtime` from its runtime asmdef when it uses the field attributes.

| Piece | Type | Use it for |
|---|---|---|
| Base window | `AgesWindow` | Every AGES window: header (title, library status chip, docs `?`, overflow menu), content, issue list, status bar; F1/F5; refresh timer that runs only while visible; play-mode aware. |
| Base inspector | `AgesInspector` | Every custom inspector: header strip, default property fields, cook status, issue list with fixes, docs link. |
| Stylesheet | `AgesStyles.Apply(root)` | `Ages.uss` + `AgesDark.uss`/`AgesLight.uss`. Classes in §2. |
| Status chip | `StatusChip` | OK / warning / error / off / busy pill. |
| Native library status | `NativeLibraryStatus` | Library name, build id, generation, source (dev build vs packaged), memory; **Swap now**, **Revert**, **History** buttons. |
| Handle picker | `HandlePicker` | Choose a live native object (an instance, a world, a player) from a searchable list, or pick it from the scene selection. Source: `IHandleSource`. |
| Tag picker | `TagField` + `[AgesTag]` drawer | Hierarchical tags (`A.B.C`) with search, chips for multi-tag fields, unknown tags flagged inline. Sources register through `AgesTagSources`. |
| Timeline strip | `TimelineStrip` | Time ruler with playhead, keyframe ticks, marker pins and ranges; drag to scrub. Replay, clips, warp windows, effect durations. |
| Plot | `PlotView` | Rolling or fixed line plot, several series, legend; attribute plots, loss curves, frame timings. |
| Stats panel | `StatsPanel` | Two-column live key/value grid with units and change flash. |
| Log view | `LogView` | Native log messages (`[ages:<system>]`) with level filters, system filter, search, copy. Fed by `AgesLogBuffer`. |
| Issue list | `IssueList` + `AgesIssue` | Validation results with severity, ping-to-object and a fix button. |
| Cook status | `CookStatusView` | For assets cooked to native blobs: size, hash, cooked-at, stale flag, **Cook** button, last cook error. |
| Section | `AgesSection` | Collapsible titled card whose open state is remembered per user. |
| Undo helper | `AgesUndo` | Record, set dirty and record prefab modifications in one call. |
| Hub | `AgesHubWindow` (`Window/AGES/Hub`) | Installed systems, library versions, hot-swap status, EULA acceptance, each system's tools, and **Available systems**: every package in `Editor/Hub/AgesCatalog.json` with install / update / remove (dependencies first, same git `#ref` or `file:` folder as core). Regenerate the catalog with `scripts/gen_hub_catalog.py` after a `package.json` change. |
| System setup | `IAgesSystemSetup`, `AgesSetupKit`, `AgesSetups` | A system's one-click setup in the Hub: each installed system row shows Ready or Needs setup and a **Set up** button (renderer features, project settings, scene objects, default assets under `AgesPaths`), with **Set up all installed** and **Undo**. A new system with a prerequisite adds an `IAgesSystemSetup` to its editor assembly (steps look before they act, so a second run changes nothing); `docs/dev/status/hub-setup.md` lists every system. |
| Presets | `[AgesPreset]` + `AgesPresetBar` | A static method that adds a configured, editable setup to the open scene as one Undo step. Each preset also has a `GameObject/AGES/<System>/<Preset>` menu item (a test checks the path), appears in the Hub row of its package and, where a system has a window or inspector, in a Presets dropdown with **Add to scene**. Assets go through `AgesPaths`. |
| Tool registration | `[AgesTool]` | Puts a window or command on the hub's tool list for its package. |
| Preferences | `Preferences > AGES`, `Project Settings > AGES` | Hot-swap watch, native preset, verbose log, log buffer size; build gate. |
| Gallery | `Window/AGES/Editor Kit/Controls Gallery` | Every shared control live, the reference for every control. |

Use these instead of writing your own. If a system needs a variant, extend the shared control in `com.twest.ages.editor` rather than copying it.

## 2. Look and layout

**Theme.** `Ages.uss` builds on Unity's editor theme variables (`--unity-colors-window-background`, `--unity-colors-default-text`, `--unity-colors-default-border`, `--unity-colors-helpbox-background`, `--unity-colors-highlight-background`, …), always with a fallback value. `AgesDark.uss`/`AgesLight.uss` define only the AGES status palette:

| Variable | Meaning |
|---|---|
| `--ages-accent` | AGES accent (selection outlines, active tab underline, primary button) |
| `--ages-ok`, `--ages-warn`, `--ages-error`, `--ages-off`, `--ages-busy` | status colours (chips, cell states, node badges) |
| `--ages-panel`, `--ages-panel-border` | card background and border |
| `--ages-muted` | secondary text |
| `--ages-plot-1` … `--ages-plot-6` | series colours (colour-blind-safe order) |

Systems use the **same state colours** for the same meaning everywhere (a loaded cell, an active effect, a running node, a recording are all `--ages-ok`; pending/loading is `--ages-busy`; culled/disabled is `--ages-off`).

**Classes** (all in `Ages.uss`): `.ages-root`, `.ages-header`, `.ages-toolbar`, `.ages-content`, `.ages-statusbar`, `.ages-section`, `.ages-card`, `.ages-row`, `.ages-grow`, `.ages-muted`, `.ages-mono`, `.ages-primary` (button), `.ages-chip--ok|warn|error|off|busy`, `.ages-empty` (empty-state message), `.ages-split` (two panes).

**Window anatomy** (every `AgesWindow`):

```
┌───────────────────────────────────────────────────────────────┐
│ ▣ Window title          [● hsm gen 3]  [toolbar …]   [?] [⋮] │  header: title, library chip, window toolbar, docs, menu
├───────────────────────────────────────────────────────────────┤
│                                                               │
│  content (panes, lists, graph, plots)                         │  .ages-content; split panes via TwoPaneSplitView
│                                                               │
├───────────────────────────────────────────────────────────────┤
│ ⚠ 2 issues ▸                                                  │  issue list, collapsed when empty
├───────────────────────────────────────────────────────────────┤
│ Edit mode · library libages_hsm.so (dev) · refreshed 0.1 s   │  status bar
└───────────────────────────────────────────────────────────────┘
```

**Inspector anatomy** (every `AgesInspector`): a thin header row (type badge, cook status chip, `?`), then the fields grouped in `AgesSection`s in the order a user fills them in, then the issue list, then (for cooked assets) the cook status row. Advanced fields go in a collapsed "Advanced" section. Read-only derived values (cooked size, counts, radii in metres) are shown greyed next to the field they come from, not in a separate debug dump.

**Text.** Sentence case. Units on every number (`m`, `°`, `ms`, `MiB`). Say what a field does, in plain words, in its tooltip (`[Tooltip]`). UI words come from the system's design (e.g. "Effect", "Cell", "Generator"); no Epic product names.

**Empty states.** Every list and window says what to do when empty ("No streaming world in the open scenes. Add one: GameObject > AGES > World Streaming > Streaming World") with a button that does it.

**Density.** Debug windows are dense (monospace numbers, small rows); authoring inspectors are calm (sections, generous spacing). Virtualise (`ListView`, `MultiColumnListView`, `TreeView`) every list that can pass 100 rows.

## 3. Menus, creation and icons

| Place | Path | Content |
|---|---|---|
| Window menu | `Window/AGES/Hub` | The hub (shortcut **Shift+Alt+H**, rebindable). |
| | `Window/AGES/<System>/<Window>` | Every window of a system (only windows; samples and validators are commands, see Tools), e.g. `Window/AGES/Ability/Ability Debugger`. Priority groups: authoring windows first, debuggers after a separator. |
| Tools menu | `Tools/AGES/<System>/<Command>` | Commands that run and finish: Validate All, Cook All, Split Scene…, Build Proxies, Set Up Scene. Never a window. Core commands stay at `Tools/AGES/…` (Swap Now, Use Vulkan on Linux, Configure Native Plugins, Check Binding Layout); About and Swap History are windows under `Window/AGES`. |
| Create menu | `Assets/Create/AGES/<System>/<Asset>` | `[CreateAssetMenu]` on each authoring asset; Graph Toolkit graphs through `GraphDatabase.PromptInProjectBrowserToCreateNewAsset<T>()` on the same path. |
| GameObject menu | `GameObject/AGES/<System>/<Object>` | Ready-made objects (a world, a source, a generator) with `GameObjectUtility.SetParentAndAlign`, `Undo.RegisterCreatedObjectUndo` and selection, so they also appear in the Hierarchy's right-click menu. |
| Add Component | `Component/AGES/<System>/<Component>` | `[AddComponentMenu]` on every component. |
| Context menus | `CONTEXT/<Type>/AGES/<Action>`, `Assets/AGES/<System>/<Action>` | Actions on a component or selected assets (e.g. "Retarget to…", "Cook", "Open in Debugger"). Right-click entries always sit in an `AGES` submenu. |

Each window opener is also an `[AgesTool]` (§1) so the hub lists it.

**System names in menus.** `<System>` is the Hub display name without the "AGES " prefix (`Dynamic Global Illumination`, `Virtual Shadow Maps`, `Animation Core`, `Audio Modulation`, `Custom Characters`, `Geometry Processing`, `Input Mapping`, `Procedural Graph`, `Virtual Texturing`, ...); the base packages use `Core` and `Editor Kit`. So a system has one name in the Hub, the Window menu, the Create menu, the Add Component menu and the docs. `scripts/check_menu_paths.py` (run by `release_check.sh`) fails on a path outside a system submenu, a right-click entry outside `AGES`, an action under Window, or a window under Tools.

**Hub updates from GitHub.** The **Updates from GitHub** card asks the public GitHub API (no token) for the newest commits on `main` of the AGES repository and compares the newest hash with the commit each installed git package is locked to (`packages-lock.json`). A system that is behind shows **Update available**; **Update all** re-adds every behind package in one Package Manager call so they stay consistent, and **What changed** lists the commit subjects in between. Packages from a local folder, embedded in `Packages/`, from a registry, from another repository or pinned to a tag or commit are skipped with a note. Offline and rate limits only change the status chip. **Automatically update AGES** (per user, EditorPrefs, off by default) and a frequency (when the editor starts / once a day) make the editor update by itself outside Play mode and compiles and log one line; with it off, the Hub shows the notice and the console gets one line per day. Code: `AgesUpdateCheck.cs` (remote, comparison, schedule; tested with a fake remote), `AgesUpdates.cs`, `AgesUpdatesView.cs`.

**Hub.** Each system row has a collapsible "Getting started" (the README's quick start, else a line built from its menus) with a link to the package docs, and, once installed, a **Samples** button: it imports the package's Package Manager sample into Assets/Samples and opens its scene when no open scene has unsaved changes, or runs the command that builds the sample scene. The catalog fields (`gettingStarted`, `docsUrl`, `hasSamples`, `sampleMenu`) are generated by `scripts/gen_hub_catalog.py`.

**Text.** UI text uses US spelling (`scripts/check_ui_spelling.py` in `release_check.sh`). Every serialized field has a `[Tooltip]` (written from its doc comment or by hand; `scripts/gen_tooltips.py --list` shows what is still missing).

**Icons.** Every asset type and component has a 32 px PNG in `Editor/Icons/<Name>.png`, set with `[Icon("Packages/<pkg>/Editor/Icons/<Name>.png")]` on the class (a runtime class may carry it; the PNG is never in a player). One icon serves both skins: a system silhouette in the system's accent with a dark outline (types without a hand-drawn silhouette get a rounded badge in the system accent with a two-letter monogram, one per kind), plus a white corner glyph with a dark outline for the kind (page = asset, gear = component, globe = world or host, tag = tags), so a Project window full of AGES assets reads at a glance. Draw them with `scripts/gen_editor_icons.py` (add the system's silhouette and rows there; it also writes `.meta` files with stable GUIDs). The kit's `AgesIconImporter` imports anything under `Packages/com.twest.ages*/Editor/Icons/` as an uncompressed GUI texture without mipmaps. A window's tab uses its main type's icon. Graph assets use the same icon in the Graph Toolkit window tab.

**Drag and drop.**
- Object fields and lists accept drops of the right type; lists accept many at once and show a drop outline (`.ages-drop-target`).
- Graph canvases: dropping a supported asset creates its node (e.g. a mesh onto a procedural graph creates a spawner entry; a clip onto a motion database adds an entry).
- Scene view: `DragAndDrop.AddDropHandler` for system assets that have an obvious scene form (a streaming layer onto an object adds a layer member; a procedural graph creates a generator).
- Hierarchy: same handlers through `DragAndDrop.AddDropHandlerV2` for the Hierarchy.

## 4. Graph editors (Graph Toolkit)

For every system with a graph (procedural generation, state machines, audio graph; abilities and dialogue later):
- **Graph class** `[Graph("<ext>")]` (or `[StateMachine("<ext>")]` for state machines on 6000.7) in the system's Editor assembly; all authoring classes `[Serializable]`.
- **Importer**: `ScriptedImporter` that loads with `GraphDatabase.LoadGraphForImporter<T>` (or `StateMachineDatabase.LoadStateMachineForImporter<T>`), cooks through the runtime's public builder API, and makes the **runtime asset the main object**. The runtime asset keeps a `Hash128` node map for debugging and never references the editor module.
- **Validation**: fast C# checks in `OnGraphChanged(GraphLogger)` / `OnStateMachineChanged(StateMachineLogger)`, plus the **native diagnostics of the last cook mapped back to nodes**. Errors carry fix actions where possible (`GraphLogAction`).
- **Ports**: typed marker classes per data kind; `IsConnectionAllowed` mirrors the native type rules. Options with units show them; count options are `.Delayed()`.
- **Custom node UI** only through `NodeView<T>` / `StateView<T>` (6000.7) and only where a plain node isn't enough (entry lists, previews).
- **Live debug**: `GraphVisualization` (`#if UNITY_EDITOR` in the runtime; the editor side subscribes) shows per-node state with the shared state colours, counts on wires and timing badges for the object selected in the Hierarchy or a `HandlePicker`.
- **Toolbar**: `GraphToolbarElement`s for "Cook", "Open debugger", "Pick target", and a docs link.
- **Creation from code** (samples, tests) goes through `UndoBeginRecordGraph` / `UndoEndRecordGraph` and `GraphDatabase.SaveGraph`.
- Public API only (`Graph`, `Node`, `IPort`, `Wire`, `State`, `ITransition`, `Condition<T>`); the `build-gtk` skill has the rules.

## 5. Inspectors and property drawers

- **Every authoring `ScriptableObject` and component** has a UI Toolkit inspector (`[CustomEditor(typeof(T))] [CanEditMultipleObjects] class TEditor : AgesInspector`). Small value types get a `PropertyDrawer` with `CreatePropertyGUI`.
- Fields are `PropertyField`s bound to `SerializedProperty`, so prefab overrides (bold, blue bar, right-click revert/apply) and multi-object editing (mixed values shown as `—`) work for free. Hand-made controls bind with `BindProperty` or `TrackPropertyValue`; never read the target object directly to show a value.
- `[SerializeReference]` polymorphic lists (solver stacks, op stacks, behaviours) use the shared **type-picker list**: "+" opens a searchable list of concrete types; each element is a collapsible card with its type name, an enable toggle and a context menu (move up/down, duplicate, reset, docs).
- Field attributes from `Ages.EditorKit.Runtime`: `[AgesTag]` (tag picker), `[AgesUnit("m")]` (unit suffix). Use Unity's own `[Range]`, `[Min]`, `[Tooltip]`, `[Header]`, `[HelpURL]` where they fit.
- **Cooked assets** show a `CookStatusView`: cooked size and hash, whether the cooked bytes are stale against the inputs, the last cook error, and a **Cook** button. Cooking on save/import is the default; the button is for retries.
- **Previews**: assets with a visual form (skeletons, rigs, clips, deformers) implement `HasPreviewGUI`/`OnInteractivePreviewGUI` with `PreviewRenderUtility`, so the Inspector preview pane works like a model's.

## 6. Undo, prefabs and multi-editing

- Prefer `SerializedObject` edits: they record Undo, dirty the asset and record prefab overrides.
- Direct writes (tools, handles, importers' "fix" actions) go through `AgesUndo.Record(target, "Action name")` / `AgesUndo.Created(go)`, which wrap `Undo.RecordObject`, `EditorUtility.SetDirty` and `PrefabUtility.RecordPrefabInstancePropertyModifications`.
- Operations over many objects use `Undo.IncrementCurrentGroup` / `Undo.CollapseUndoOperations` so one Ctrl+Z undoes the whole action.
- Undo names are verbs a user would say: "Move Goal", "Add Effect Modifier", "Split Scene".
- Handles in the Scene view (goals, volumes, cell bounds, spline knots) record Undo per drag, not per frame.
- Generated scenes and assets (splitter output, proxies, cooked data) are not undoable; their tools say so in the window before running and are non-destructive (they work on copies and are deterministic, so a re-run gives no diff).
- Every inspector is tested with two selected objects with different values.

## 7. Play mode: live debugging

Each system has a **debugger window** (and usually a Scene overlay) that works in Play mode and, where the library is alive in Edit mode, in Edit mode too.
- **Target**: follows the Hierarchy selection by default, with a pin toggle and a `HandlePicker` for objects that have no GameObject (crowd instances, data-only actors).
- **State**: what the system is doing now (active states, effects, cells, candidates) as tables and timelines, colour-coded with the shared palette.
- **Timings**: per-frame cost of the system's jobs and main-thread work (`StatsPanel` + `PlotView`), from the library's stats entry or `ProfilerRecorder` markers the binding emits.
- **Hot-swap status**: `NativeLibraryStatus` in the header; the window survives a swap and a domain reload (state rebuilt in `OnEnable`, no stale handles) and shows "swapped to gen N" in the status bar.
- **Refresh** with `schedule.Execute(...).Every(ms)` (default 100 ms, 250 ms when not focused), only while visible. Never allocate per refresh in hot paths: reuse rows, virtualised lists.
- **Pause and step**: windows that show time-based state offer Pause (`EditorApplication.isPaused`) and Step, and keep a short history ring so a user can scrub back a few seconds when paused.
- **Native log**: every debugger has a "Log" tab or pane with a `LogView` filtered to its system.

## 8. Validation

- Validation is a function `IEnumerable<AgesIssue> Validate(Object target)` per asset or component, cheap enough to run on every change (`TrackSerializedObjectValue`) and complete enough to run in `Tools/AGES/<System>/Validate All` and in the batch validators.
- An `AgesIssue` has severity, a message that says what is wrong and what to do, the object (and optional property path) it is on, and an optional `Fix` action with a label ("Add missing bone", "Create layer").
- **Fix buttons.** Every issue that has a safe, obvious fix carries it: a button on the row with a specific label ("Add all scene meshes", "Create quality asset", "Switch to Deferred"). The fix runs inside one Undo group and the list refreshes. When two or more errors or warnings have a fix, the list shows **Fix all (N)**, one undo step; info issues are never run by Fix all. Build fixes from `AgesFixes` (create a default asset, assign, add a component, find objects, add a renderer feature) and the `AgesIssue` helpers `WithCreateDefault`, `WithAddComponent`, `WithAssignFromScene`, `WithAssignOrCreateInScene`, `WithAssignOrCreateAsset`. Leave an issue without a fix when no safe one exists, and write its text in plain words (no code identifiers).
- **Create default.** A ScriptableObject type that is valid with its default values carries `[AgesDefaultAsset("<System>")]`; any `AgesInspector` field of that type that is None shows a **Create default** button that saves the asset and assigns it.
- **Where generated files go.** Never the Assets root. Shared settings and quality assets: `Assets/AGES/<System>/`; data of one scene (GI cards, bakes, caches): `<scene folder>/<SceneName>/AGES/<System>/`. Use `AgesPaths` (`Shared`, `ForScene`, `ForObject`, `NextTo`, `Unique`); the root is a project setting (Project Settings > AGES > Generated files). `scripts/check_asset_roots.py` (in `release_check.sh`) fails when code writes a default path at the Assets root.
- **Automatic over manual.** A system must not ask the user to hand-pick scene objects or repeat a setup step that the tool can do itself: do it automatically and incrementally (editor change events, a throttled scan for runtime objects) with an off switch.
- Issues show **inline** (a `HelpBox` under the field or a badge on the list row or graph node) and in the window's issue list. Clicking an issue pings and selects its object.
- Native diagnostics (`asset_diagnostics`, cook errors, `assets_link` errors) are mapped to the field or node they concern and shown the same way.
- Builds: a system may add an `IPreprocessBuildWithReport` that fails the build on errors, with the same messages.

## 9. Search and shortcuts

- Every list or table has a `ToolbarSearchField` filter (substring, case-insensitive, matches every visible column). Tables sort by clicking a header.
- Systems with many assets register a Unity **Search provider** (`[SearchItemProvider]`) or query filters (e.g. `ages:effect tag:Status.Stun`) when it helps users find assets by content.
- Shortcuts through `UnityEditor.ShortcutManagement`, ids `AGES/<System>/<Action>`, so users rebind them in Edit > Shortcuts. Global: `AGES/Open Hub` (Shift+Alt+H), `AGES/Swap Now`. In every AGES window: **F1** docs, **F5** refresh, **Ctrl+F** focus search. Debuggers: **Space** pause/resume, **.** step.

## 10. No blocking dialogs, and long work

- Never `EditorUtility.DisplayDialog*`, `DisplayProgressBar`, `DisplayCancelableProgressBar`, `ShowModal`, or `EditorUtility.OpenFilePanel` loops. File pickers (`OpenFilePanel`, `SaveFilePanel`) are fine; they are the platform picker.
- Confirmations are inline: the button turns into "Confirm split (writes 120 scenes)" / "Cancel" for 5 s. Destructive actions are undoable or work on copies.
- Long work (cooking a database, splitting a scene, training, exporting) runs as a cancellable **background task** with `Progress.Start`/`Progress.Report`/`Progress.Finish` (shown in Unity's status bar and Background Tasks window) and its own progress row in the tool's window. The editor stays usable; results arrive with `ShowNotification` and a log line.
- Batch mode: tools have a static entry point (`-executeMethod`) that runs the same code without UI.
- **Automatic hooks never block.** Anything that reacts to an edit or an import by itself (change events, `hierarchyChanged`, `OnPostprocessAllAssets`, scene open or save, `OnValidate`) must not do the work in the callback. It adds an item to an `AgesWorkQueue` (package `com.twest.ages.editor`, `Ages.EditorKit`): one item per object or asset, keyed so a repeat is dropped; the queue waits until edits stop (1 s), runs at most 4 ms per editor update, wraps each slice in `StartAssetEditing`/`StopAssetEditing` (set `BatchAssetEditing = false` only when an item must see its imported file at once), and shows one cancellable Background Tasks entry. Look up shared state once per batch, not once per object (for example one asset index, not a project search per mesh). Register what "Build now" does with `AgesBackground.RegisterBuilder`. Project Settings > AGES > **Automatic background builds** switches the waiting work off; **Build now** runs every registered builder at once. Test it: with 200 objects, the hook's reaction to a batch edit returns in under 200 ms.

## 11. Docs links

- Every window header has `?` (F1) that opens the system's page: `Packages/<pkg>/Documentation~/<page>.md` rendered on the docs site later; until then, the file in the repo (`AgesDocs.Open(pkg, page)`).
- Every authoring type has `[HelpURL]` with the same target, so the Inspector's `?` icon works.

## 12. Assemblies, files and tests

```
Packages/com.twest.ages.<sys>/
  Runtime/            Ages.<Sys>.asmdef           runtime only; may reference Ages.EditorKit.Runtime for field attributes
  Editor/             Ages.<Sys>.Editor.asmdef    includePlatforms ["Editor"]; references Ages.EditorKit, Ages.Editor, Ages.<Sys>
    Inspectors/  Windows/  Overlays/  Graph/  Import/  Icons/  UI/ (UXML, USS)
  Tests/Editor/       Ages.<Sys>.Editor.Tests     batch validators, including the editor checks below
  Documentation~/
```

- UXML and USS live next to the C# that uses them (`Editor/UI/<Window>.uxml`), loaded by path through `AgesStyles.LoadUxml("<pkg>", "UI/<Window>.uxml")`. Small windows may build their tree in C#.
- System-specific USS only adds classes prefixed `.ages-<sys>-`; it never restyles shared classes.
- **Editor checks for each system's batch validator** (print `AGES-PASS`/`AGES-FAIL`):
  - `editor.audit`: `AgesEditorAudit.Run("<pkg>")` finds no authoring type without a custom inspector or drawer, no type without an icon, no `DisplayDialog` / `DisplayProgressBar` calls, and no `UnityEditor` reference in runtime assemblies.
  - `editor.windows`: every `[AgesTool]` window opens, builds without exceptions, survives a domain reload, and closes.
  - `editor.undo`: one representative edit per inspector undoes and redoes.
- Screenshots of each window go into `docs/editor-shots/<sys>-<window>.png` with `AgesWindowCapture` (§13).

## 13. Screenshots in batch mode

Unity batch mode doesn't render editor windows to a screen, so `AgesWindowCapture` renders a window's content offscreen: it builds the window's tree into a runtime UI Toolkit panel (`PanelSettings.targetTexture`) with the editor's own common stylesheet and the AGES stylesheet, in Play mode, and saves a PNG for light and dark skins. It is close to the real window, but it is not a pixel copy of the editor (no window chrome, IMGUI parts and Scene view content don't render). Run it like this:

```
<Unity 6000.7.0f1>/Editor/Unity -batchmode -force-vulkan -projectPath "$PWD" \
  -executeMethod Ages.EditorKit.AgesWindowCapture.CaptureDocs -logFile Logs/editor-shots.log
```

A system adds its windows to the capture list with `[AgesCapture(width, height)]` on the window class.

## 14. What each system's EDITOR.md contains

1. The user's workflow in steps (create → author → test in Play mode → debug → ship).
2. Assets and components, each with its inspector layout.
3. Windows with an ASCII layout sketch, menu path, shortcut and data sources (which native entry points).
4. Scene overlays, gizmos and handles.
5. Graph editors (if any).
6. Validation rules with fixes.

## 15. Gotchas found while building the kit (Unity 6000.7)

- **Never change text, styles or children inside `generateVisualContent`**: it throws `InvalidOperationException` during rendering. Compute ranges and labels when data changes, then `MarkDirtyRepaint()`.
- This project enters Play mode **without a domain reload**, and 6000.7 **clears statics on entering Play mode**. Static registries and editor pollers need `[Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]`; code that must run across the Play transition registers its callbacks directly, not only from `[InitializeOnLoadMethod]`.
- `Object.GetInstanceID()` is an error in 6000.7 (use `GetEntityId()`).
- Narrow panes: use `ScrollView(ScrollViewMode.Vertical)`, let button rows wrap (`.ages-wrap`) and long values ellipsize (`.ages-ellipsis`).

## 16. Checklist for a new system's editor tools

Depend on `com.twest.ages.editor` (`Ages.EditorKit`). Derive every window from `AgesWindow` and every inspector from `AgesInspector`, and use the kit's controls instead of your own. Put windows under `Window/AGES/<System>/` with `[AgesTool]`, never open modal dialogs, and make the package's batch validator print `AGES-PASS` for `AgesEditorAudit.Print("<package>")` and `AgesWindowCapture.OpenEachWindow()`.

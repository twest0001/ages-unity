# AGES Editor Kit: controls for package authors

Reference: `docs/EDITOR-UX.md` §1 (repository). Live examples: Window > AGES > Editor Kit > Controls Gallery.

| Control | Main API |
|---|---|
| `AgesWindow` | override `BuildContent`, `OnRefresh`, `SystemName`, `SystemPackage`, `DocsUrl`, `RefreshMs`; use `Toolbar`, `Content`, `Issues`, `AddSearch` |
| `AgesInspector` | override `BuildBody`, `BuildHeader`, `Validate(Object)`; helpers `AddFields`, `Field(path)` |
| `AgesStyles` | `Apply(root)`, `LoadUss(pkg, path)`, `LoadUxml(pkg, path)`, `Icon(name)` (a built-in editor icon) |
| `AgesIconImporter` | Imports `Packages/com.twest.ages*/Editor/Icons/*.png` as GUI textures; draw icons with `scripts/gen_editor_icons.py` |
| `StatusChip` | `Set(AgesStatus, text, tooltip)` |
| `NativeLibraryStatus` | `new(system, package, compact)`, `Refresh()` |
| `HandlePicker` | `new(label, IHandleSource)`, `Value`, `Changed`, `FollowSelection` |
| `TagField`, `[AgesTag]` | `new(label, multiple, root, source)`, `Value`/`Values`, `Changed`; sources: `AgesTagSources.Register` |
| `TimelineStrip` | `SetRange`, `SetKeys`, `SetMarkers`, `SetRanges`, `Time`, `TimeChanged` |
| `PlotView` | `AddSeries`, `Push`, `SetValues`, `MinY`/`MaxY`, `LogY`, `Unit` |
| `StatsPanel` | `Set(key, value, status)`, `Bytes(n)` |
| `LogView`, `AgesLogBuffer` | `new LogView(system)`; `AgesLogBuffer.Entries`, `Changed` |
| `IssueList`, `AgesIssue` | `Set(issues)`; `AgesIssue.Error(...).WithFix(label, action).At(path)` |
| `CookStatusView` | `new(cook)`, `Set(bytes, hash, cookedUtc, stale, error)`, `SetBusy` |
| `ManagedReferenceList` | `new(arrayProperty, baseType, title)` |
| `AgesSection`, `AgesCard` | collapsible remembered section; bordered card |
| `AgesDropdown` | `Show(anchor, title, entries, picked)` |
| `AgesUndo` | `Record`, `Changed`, `Modify`, `Created`, `Group` |
| `[AgesTool]`, `[AgesCapture]` | hub tool list; batch screenshots |
| `AgesEditorAudit` | `Run(package)` for validators |

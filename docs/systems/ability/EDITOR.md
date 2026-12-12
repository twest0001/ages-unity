# Abilities: editor tools (`com.twest.ages.ability`)

*Follows `docs/EDITOR-UX.md`; built on `com.twest.ages.editor`. Data model: `docs/systems/ability/DESIGN.md` §8. UI words: Ability, Effect, Attribute, Tag, Cue (no Epic product names).*

Menu roots: `Window/AGES/Abilities/…`, `Tools/AGES/Abilities/…` (Validate All, Import Tags…, Import Curve Table…), `Assets/Create/AGES/Abilities/…`, `Component/AGES/Abilities/…`, `GameObject/AGES/Abilities/Ability World`.

## 1. Workflow

1. **Tags** in the shared `TagRegistry` (one registry for every AGES system; the ability package registers its importers and `AgesTagSources` add-action). `Window/AGES/Abilities/Tag Manager`.
2. **Attributes**: an `AttributeSchema` asset; curves in `CurveTable`s (CSV/JSON import by drag-and-drop onto the asset).
3. **Effects and abilities**: `EffectDefinition`, `AbilityDefinition` assets, formulas in `CalcFormula`.
4. **Try it** without Play mode: `Window/AGES/Abilities/Effect Simulator`.
5. **Scene**: `GameObject > AGES > Abilities > Ability World`, `AbilityActor` on characters.
6. **Debug** in Play mode: `Window/AGES/Abilities/Ability Debugger`.

## 2. Assets and inspectors

All derive `AgesInspector`; every tag field uses `[AgesTag]` (or `TagField` in multiple mode for tag lists); live validation through the native `assets_link` in an editor-only context runs on every change (debounced 300 ms).

**`EffectDefinition`** (the heaviest inspector; sections in the order a designer fills them):

```
┌ Effect Definition: Burning                                       ● Cooked  [?] ┐
├ ▾ Duration ─────────────────────────────────────────────────────────────────── ┤
│ Policy  [Has duration ▾]   Duration [ 6.0 ] s   Period [ 1.0 ] s  ☑ execute on apply │
├ ▾ Stacking ─────────────────────────────────────────────────────────────────── ┤
│ [By source ▾]  limit [3]  refresh [On apply ▾]  period reset [Never ▾]  overflow… │
├ ▾ Modifiers ────────────────────────────────────────────────── [+ Modifier] ─── ┤
│ ┌ Health  [Add ▾]  magnitude [Scalable ▾] -4 × curve "BurnDmg" ⋮ ┐               │  card per modifier; attribute picker
│ └ requires: source tags [Status.Burning ×] [+]                    ┘               │  lists the schema's attributes
├ ▾ Tags this effect gives ───────── [Status.Burning ×] [+]                         │  sections named by what they do
├ ▾ Blocks abilities with ────────── [Ability.Action ×] [+]                         │
├ ▾ Applied only if target has ──── …   ▸ Removed when target has …                 │
├ ▾ Cues ────────────────────────── [Cue.Burning ×] [+]                            │
├ ▸ Executions  ▸ Immunity & remove-other  ▸ Additional effects  ▸ Granted abilities│  collapsed until used
├──────────────────────────────────────────────────────────────────────────────── ┤
│ ⚠ Stacking "by source" with limit 0 never stacks. [Set limit 1]                   │  IssueList with fixes
│ Cook: 412 B · hash 3fa1… · [Cook] · [Try in Effect Simulator]                     │
└─────────────────────────────────────────────────────────────────────────────────┘
```

| Asset | Inspector highlights |
|---|---|
| `TagRegistry` | Tree of tags (`TreeView`) with search, add child, rename (with reference fix-up across assets, previewed inline before applying), "Find usages", common-replicated toggle; import buttons (text, ini, CSV) |
| `AttributeSchema` | Table: name, default (value or curve), min/max (attribute pickers or constants), replicated, owner-only, meta; meta rules list; bound-cycle check inline |
| `CurveTable` | Rows table with an `AnimationCurve` mini-preview per row; drop CSV/JSON to import; resample warning shown on rows that had weighted keys |
| `CalcFormula` | **Formula editor** (below) |
| `AbilityDefinition` | Policies (instancing, net execution), tag lists by what they do, cost/cooldown effect pickers (with "Create cost effect" button), triggers, behaviour type picker (`[SerializeReference]` + `ManagedReferenceList`-style picker) |
| `CueLibrary` | Tag → handler table, drag a prefab onto a row; unknown cue tags flagged |

**Formula editor** (`CalcFormula` inspector and a pop-out `Window/AGES/Abilities/Formula Editor`):
```
│ a * (1 + Source.Power / 100) - Target.Armor            │  TextField, monospace, syntax colouring by token class
│ ✓ compiles · 11 ops · captures: Source.Power, Target.Armor │  live compile through the editor-side compiler
│ Try: Source.Power [40]  Target.Armor [12]  a [20] → 16.0 │  instant evaluation
```
Errors point at the column (`^` marker row) with a message.

## 3. Windows

### 3.1 Effect Simulator (`Window/AGES/Abilities/Effect Simulator`)

Runs a private native world (edit mode). Data: `frame_step`, attribute and effect reads.
```
┌ Effect Simulator  Schema [Hero ▾] Level [5]  [● ability gen 1]   [Reset] [?] ┐
├────────────────────────────┬─────────────────────────────────────────────────┤
│ Apply                      │ Attributes over time (PlotView, one series each) │
│ [Burning ▾] [Apply] ×1     │   Health ────╲____╲____                          │
│ [Haste   ▾] [Apply]        │   Mana   ─────────────                           │
│ Time  [▶ 1×] [Step 0.1 s]  │                                                 │
│ t = 3.4 s                  ├─────────────────────────────────────────────────┤
│ Active effects             │ Event log (filters: applied, removed, executed,  │
│  Burning ×2  ▓▓▓▓░░ 2.6 s  │  cue, blocked)                                  │
└────────────────────────────┴─────────────────────────────────────────────────┘
```

### 3.2 Ability Debugger (`Window/AGES/Abilities/Ability Debugger`, Play mode)

Target: selection or `HandlePicker` over data-only actors (crowd mode). Data: `attribute_mods`, tag counts, active effects, grants, activation states, event ring; M2: prediction journal.
```
┌ Ability Debugger  [Target: Hero ▾][Follow] [⏸][⏭]         [● ability gen 3] [?] ┐
├ [Attributes] [Tags] [Effects] [Abilities] [Events] [Prediction] ── tabs ─────────┤
│ Attributes: name │ base │ current │ breakdown (mods as chips: +10 Haste, ×1.5 …) │
│ Effects:  Burning ×2 by Imp   ▓▓▓▓▓▓░░░ 2.6/6 s   period ●○○  [Remove]          │  TimelineStrip ranges per effect
│ Abilities: Fireball  ● ready │ cooldown ▓▓░░ 1.2 s │ cost Mana 20 │ [Activate]    │
│ Events: virtualised LogView-style list, filters by kind, search                   │
└──────────────────────────────────────────────────────────────────────────────────┘
```
"Activate", "Apply effect…" and "Remove" act on the live world (Play mode only, logged).

### 3.3 Tag Manager (`Window/AGES/Abilities/Tag Manager`)

Shared with smart objects (the window lives in the ability package only if `com.twest.ages` doesn't grow one). Tree + search + usages pane (assets and scene objects that reference the selected tag, click to ping).

## 4. Scene view

- Gizmo on `AbilityActor` (selected): name, top attributes as bars, active effect icons.
- Overlay "AGES Abilities" in Play mode: toggle floating bars for all actors, filter by tag.

## 5. Graphs (milestone 3)

Graph Toolkit editors for formulas and ability behaviours come in DESIGN M3 (`[Graph("abilityflow")]`, nodes for waits and effect application, cooked to the same `AbilityBehaviour` data). Not before the inspectors and debugger are done.

## 6. Validation (with fixes)

| Check (native `assets_link` or C#) | Fix |
|---|---|
| Modifier attribute not in the schema | "Add attribute to schema" |
| Cue tag outside the cue root | "Move under Cue." |
| Bad stacking combination | the specific setting (e.g. "Set limit 1") |
| Cycle in attribute bounds | "Clear max of X" |
| Unknown tag | "Add to tag registry" |
| Ability cost effect has no negative modifier | "Open cost effect" |
| `AnimationEvent` `event:`/`cue:` tag unknown (clip scanner) | "Add tag" / "Ping clip" |

## 7. Build order

1. `[AgesTag]` everywhere + Tag Manager; `AttributeSchema`, `CurveTable` inspectors with import.
2. `EffectDefinition` and `AbilityDefinition` inspectors with live native validation.
3. Effect Simulator (designers can work before any scene exists).
4. Ability Debugger, Scene overlay.
5. Formula editor polish; Graph Toolkit editors in M3.

# Virtual shadow maps: editor tools (`com.twest.ages.shadows`)

*Follows `docs/EDITOR-UX.md`; built on `com.twest.ages.editor`. Data: `docs/systems/vsm/DESIGN.md` §9. A rendering system: most of its editor value is in the settings inspector, the debug views and the debugger window.*

Menu roots: `Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger` (DESIGN's `Window/AGES/Virtual Shadow Maps` moves under the system folder), `Tools/AGES/Virtual Shadow Maps/Set Up Scene`, `Tools/AGES/Virtual Shadow Maps/Validate`, `Assets/Create/AGES/Virtual Shadow Maps/Shadow Settings`, `Component/AGES/Shadows/…`.

## 1. Workflow

1. Add `AgesShadowsRendererFeature` to the URP renderer (the settings inspector offers **"Add to active renderer"** when it's missing, with Undo).
2. Create `AgesShadowSettings` (or start from a preset: Low / Medium / High / Epic-quality presets are named by quality, not product).
3. `Tools/AGES/Virtual Shadow Maps/Set Up Scene`: adds `AgesShadowLight` to the main directional light and `AgesShadowCaster(Static)` hints from static flags; shows a summary of what it changed (undoable as one group).
4. Look at the Scene/Game view; switch debug views from the overlay.
5. `Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger` for pages, cache and pool.

## 2. Inspectors

**`AgesShadowSettings`** (the main tool; everything in metres, degrees and MiB):
```
┌ Shadow Settings: High                                              [Preset ▾] [?] ┐
├ ▾ Page pool ─────────────────────────────────────────────────────────────────────┤
│ Pages [ 4096 ]  → 512.0 MiB GPU memory   ▓▓▓▓▓▓░░ of 8 GiB VRAM                    │  estimate updates live
├ ▾ Clipmap ───────────────────────────────────────────────────────────────────────┤
│ First level [ 6 ] → radius 0.64 m     Last level [ 22 ] → radius 41.9 km          │  levels shown as radii
│  ●──●───●────●──────●──────────●─────────────────── (log ruler of level radii)     │  TimelineStrip in log scale
│ Coarse levels [ 2 ]                                                               │
├ ▾ Filtering (SMRT) ── quality [High ▾]  rays [8]  samples [8]  … ─────────────────┤
├ ▾ Bias ── constant [0.02]  slope [0.5]  normal offset …                           │
├ ▾ Caching ── ☑ caching  ☑ static separation  ☑ HZB culling                        │
├ ▸ Debug ── default view [Off ▾]                                                   │
│ Renderer: ● feature present in "URP-HighFidelity-Renderer"   [Select renderer]    │
└──────────────────────────────────────────────────────────────────────────────────┘
```
- `AgesShadowsRendererFeature` (drawn inside the renderer asset): settings picker, inline settings `InspectorElement`, a status line (pool use, last frame ms when playing).
- `AgesShadowLight` on a `Light`: resolution bias (slider with "sharper/softer" end labels), source radius / sun angle (`[AgesUnit("°")]`), force-invalidate button, dither scale; a note when the light isn't the main light (M3 for locals).
- `AgesShadowCaster`: invalidation mode with a one-line explanation of each choice; "often moving" toggle.

## 3. Debugger window (`Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger`)

Data: `get_stats`, `debug_dump`; buttons call the existing invalidate/caching API.
```
┌ Virtual Shadow Maps  [Camera: Main ▾]  [Invalidate all] [Caching ☑]        [● vsm gen 1] [?] ┐
├──────────────────────────────────────┬────────────────────────────────────────────────────────┤
│ Pages per frame (PlotView, stacked):  │ Pool  ▓▓▓▓▓▓▓▓▓░░░  3,212 / 4,096 pages (78%)            │
│  requested ── cached ── invalidated   │ Global bias now 0.031 · overflow ○ none                 │
│  ── empty                             │ Stats: lights 1 · cache entries 23 · casters 1,912      │
│                                       │   static 1,780 · dynamic 132                            │
├──────────────────────────────────────┴────────────────────────────────────────────────────────┤
│ [Lights] [Cache entries] [Casters] [Dump]   tables from debug_dump, search, click → ping caster │
└──────────────────────────────────────────────────────────────────────────────────────────────┘
```
Overflow and pool exhaustion show as `IssueList` warnings with fixes ("Raise pool to 6,144 pages").

## 4. Scene view

- **Overlay "AGES Shadows"**: debug view dropdown (Off, Clipmap level, Cached vs. uncached, Static vs. dynamic, Page age, Physical pool), applies to Scene and Game views; quick toggles for caching and static separation.
- Gizmos: caster bounds of the selection (replaces UE's caster-bounds shader); clipmap level rings around the camera when the overlay's "levels" is on.

## 5. Validation (with fixes)

| Check | Fix |
|---|---|
| Feature not on the active URP renderer | "Add to active renderer" |
| Main light has no `AgesShadowLight` | "Add" |
| Graphics API without wave ops / 64-bit atomics (D3D11) | message only (falls back) |
| Pool estimate above 50% of VRAM | "Lower to N pages" |
| URP cascade shadows still on for the main light | "Starve URP cascades" (sets the shadow rendering layer as DESIGN §9 says) |

## 6. Build order

1. Settings inspector with estimates, feature inspector, "Add to active renderer".
2. Set Up Scene command; light/caster inspectors.
3. Debugger window with stats; then the debug-view overlay (needs the ported debug shaders, M2).

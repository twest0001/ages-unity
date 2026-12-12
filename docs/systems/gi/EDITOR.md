# Global illumination: editor experience

Follows `docs/EDITOR-UX.md`. Code: `Packages/com.twest.ages.gi/Editor/`.

## 1. Workflow

1. Add the renderer feature to the URP renderer (Deferred).
2. `GameObject > AGES > Dynamic Global Illumination > GI World`.
3. Select meshes, `Tools > AGES > Dynamic Global Illumination > Add Selection`.
4. Optional: create card sets (the GI Object inspector offers it) and a GI Quality asset.
5. Debug with `Window > AGES > Dynamic Global Illumination > Debugger`.

## 2. Assets and components

| Type | Inspector | Validation and fixes | State |
|---|---|---|---|
| GI World | fields, Debugger button | no URP, no renderer feature, forward renderer, no objects | done |
| GI Object | fields | no mesh; card set of another mesh; unreadable mesh (fix: create card set) | done |
| GI Card Set | fields, card count, Bake Cards | no mesh; stale or unbaked (fix: bake); multi-edit | done |
| GI Quality | preset buttons (Performance, Balanced, High), fields | atlas edge not a multiple of 128; maximum below minimum (fixes: correct the value) | done |

## 3. Debugger window

```
[GI Debugger]  [library chip] [Recapture] [?]
> Scene          world, objects, meshes
> Camera         popup; cards wanted/in atlas/captured/dropped, atlas %, probes
> Capture atlas  layer popup (albedo, normal, emissive, depth); image
[issues]
```

Data: `AgesGIWorld.Views()` (`view_stats`, frame counts, `view_get_settings`).

## 3b. Card Baker window

`Window > AGES > Dynamic Global Illumination > Card Baker`. Counts the project's card
sets and lists the stale ones; **Bake Stale**, **Bake All** and **Create for
Selection** (one set per mesh), each with progress and cancel.

## 4. Gizmos

Selecting a GI Object with a card set draws its card boxes.

## 5. Not built yet

- Icons (`Editor/Icons/*.png` with `[Icon]`, drawn by `scripts/gen_editor_icons.py`).
- 3D card preview in the card-set inspector; Scene overlay; surface cache,
  probe and indirect-only views.
- `AgesGICameraSettings` per-camera component.

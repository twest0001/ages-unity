# Virtual texture editor tools (`com.twest.ages.vt`)

Follows `docs/EDITOR-UX.md`. Built by track D.

**Built so far:** the create-volume menu, a volume inspector (asset warning, library error, fit to selection, re-render and debugger buttons), face handles that resize the box and a text statistics window with a mip-level colour toggle at the debugger's menu path. Everything else below is not built.

## 1. Workflow

1. `GameObject > AGES > Virtual Texturing > Volume` creates a volume and asks for an asset (inline "Create asset" button).
2. "Fit to selection" sets the box from the selected terrain or renderers.
3. Add `Virtual Texture Writer` to what should be baked into it (terrain, roads, decals). The volume inspector lists the writers.
4. Give the ground a material that samples the virtual texture (`AGES/Virtual Texture/Lit`, or the Shader Graph function).
5. Press Play, or work in Edit mode: pages render as the Scene camera moves.
6. Tune with the debugger: pool size, uploads per frame, mip bias.

## 2. Assets and components

| Type | Inspector sections |
|---|---|
| `AgesVirtualTexture` | Content (material type), Size (pages, page size, border; derived virtual size, texels per metre for the selected volume, atlas and page-table memory greyed), Quality (compression, low mips removed, priority, continuous update) |
| `AgesVirtualTextureVolume` | Asset, Bounds (fit button), Writers (list, add selected), Status chip |
| `AgesVirtualTextureWriter` | Target volumes, bounds |
| `AgesVirtualTextureQuality` | Budgets, Residency, Pools (pages per format, memory) |

## 3. Windows

`Window/AGES/Virtual Texturing/Virtual Texture Debugger` (`AgesWindow`, `[AgesTool]`):

```
┌ Virtual Texture Debugger   [● vt gen 1]  World ▾   [Pause][Step][Flush]  ? ⋮ ┐
│ Textures     │ Pool atlas: [layer ▾] image with slot overlay               │
│  Ground 32%  │  (colour = texture, outline = locked, dim = unused frames)  │
│  Roads   4%  ├─────────────────────────────────────────────────────────────┤
│              │ Page table: texture ▾ mip ▸ image (colour = level shown)    │
├──────────────┴─────────────────────────────────────────────────────────────┤
│ requested · resident · produced · throttled · failed · mip bias  (plot)    │
└────────────────────────────────────────────────────────────────────────────┘
```

Data: `debug_pool_pages`, `pool_info`, `texture_info`, `ages_vt_frame_output` statistics.

## 4. Scene view

Volume wire box with a UV origin marker and handles; overlay "Virtual Texture" with toggles for mip colours, page borders and "bounds only".

## 5. Validation (inline, with fixes)

| Issue | Fix |
|---|---|
| Volume has no asset / zero size | Create asset / Fit to selection |
| No writers | Add selected |
| Pool over-subscribed for several seconds (mip bias > 0) | Grow pool |
| Compression not supported on this graphics API | Turn compression off |
| More than 16 volumes enabled | Disable the extra ones (ping them) |
| Renderer feature missing on the active renderer | Add feature |
| Material on the ground does not sample the texture | Assign sample material |

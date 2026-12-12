# Distance fields: editor tools

Written with the code; **the windows and inspectors compile but have not been opened or screenshotted**. Shape: `docs/EDITOR-UX.md` section 14.

| Tool | Where | State |
|---|---|---|
| Mesh Distance Field asset and inspector | `Assets/Create/AGES/Distance Fields/Mesh Distance Field`; context command on a mesh | options, Bake, per-mip sizes, stale warning with a fix. Slice preview missing |
| Baker window | `Window/AGES/Distance Fields/Baker` | drop meshes or prefabs, bake all stale, cancel, `Progress` task |
| Debugger window | `Window/AGES/Distance Fields/Debugger` | registration counts only; view statistics wait for the renderer |
| Occluder inspector and gizmo | `Component/AGES/Distance Field Occluder` | issues with fixes; bounds gizmo. Brick boxes missing |
| Menus | `GameObject/AGES/Distance Fields/World`, `Tools/AGES/Distance Fields/Add Occluders To Selection` | done |
| Scene view overlay (view modes) | | **not written**: needs the shaders |
| Icons | | **not made** |

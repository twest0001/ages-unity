# Rig Graph editor

Package `com.twest.ages.rigvm`, namespace `Ages.Rigvm` (editor: `Ages.Rigvm.EditorTools`).
Sections marked *planned* have no code.

## 1. Workflow
1. **Create:** `Assets > Create > AGES > Rig Graph > Rig Hierarchy`, then *Import From Selected Skeleton*.
2. **Author:** add nulls, controls and curves in the Rig Hierarchy window; wire the graph (*planned*; until then `RigGraphBuilder` builds and compiles a program from code, and `RigGraphAsset.SetProgram` stores it).
3. **Test:** add *AGES Rig Graph* to the character, assign the program, enter Play mode, drag position controls with the *AGES Rig Controls* tool.
4. **Debug:** open the Rig Debugger and pick the rig.
5. **Ship:** the cooked bytes are in the assets; the player needs only the native library.

## 2. Assets and components
| Type | Inspector |
|---|---|
| `RigHierarchyAsset` | Import, Open Rig Hierarchy and Cook buttons; element list; issues |
| `RigGraphAsset` | hierarchy reference; issues (program missing) |
| `RigGraph` | program, seed; issues (bones missing) |

*Planned:* variables and controls on the `RigGraph` inspector, icons, a status chip for stale cooks.

The skeleton's root transforms must be direct children of the component's object. Import includes every transform between the object and a skin bone, so each bone's parent is its Unity parent.

## 3. Windows
**Rig Hierarchy** — `Window > AGES > Rig Graph > Rig Hierarchy`. Natives: `hierarchy_cook`.
```
[icon] Rig Hierarchy   [library]                     [?]
Hierarchy  [ RigHierarchyAsset      ]
[Add Null] [Add Control] [Add Curve] [Remove]
  root  (Bone)
    spine  (Bone)
      aim  (Control)
```
New elements become children of the selection. Bones are not removed by hand: re-import.
*Planned:* rename, reparent by drag and drop, shapes, limits.

**Rig Debugger** — `Window > AGES > Rig Graph > Rig Debugger`. Natives: `set_debug`, `debug_nodes`.
```
[icon] Rig Debugger    [library]                     [?]
Rig  [ RigGraph in scene            ]
node 3: 1 visit(s), order 2
```
*Planned:* highlight in the graph, pin values (`debug_pin`), timings. Neither window has a shortcut.

## 4. Scene view
`RigControlTool` (an `EditorTool` for `RigGraph`): a position handle and name per position control (`get_transforms`, `get_controls`, `set_controls`). *Planned:* other control types, shapes, undo, Edit-mode preview.

## 5. Graph editor (planned)
Graph Toolkit, `.agesrig` files with a `ScriptedImporter` that calls `hierarchy_cook` and `compile`. Node types and pins come from `node_type_info` and `node_type_pin`, as `RigGraphBuilder` reads them. Diagnostics map to nodes through `node_id`.

## 6. Validation
| Rule | Fix |
|---|---|
| Element without a name, or a duplicate name within a kind | rename |
| Parent not an earlier element; bone under a non-bone | change the parent |
| Hierarchy not cooked | **Cook** button |
| Program asset without hierarchy or program | assign / compile |
| Character lacks a bone | rename or re-import |

## 7. Build order
1. Package, library handle, assets, component and system (done in code).
2. Compiler (track B), so `RigGraphBuilder` produces programs.
3. Validator green; then the graph editor.
4. Handles for all control types, debugger highlighting, trace queries through `RaycastCommand`.

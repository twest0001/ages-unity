# AGES Dialogue

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Branching conversations: a node shows a line or runs a task; the choices belong to the nodes they lead to; requirements read per-conversation variables; effects change them. Design: `docs/systems/dialog/DESIGN.md`.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). Known gaps: `docs/STATUS.md`.

## Use

1. **Assets > Create > AGES > Dialogue > Dialogue.** Declare variables, add an entry point and nodes, link them. The inspector lists problems and offers fixes.
2. **GameObject > AGES > Dialogue > Dialogue Runner**, or drop the dialogue into the Scene view.
3. Listen to the runner and answer it:

```csharp
runner.LineShown += line => subtitle.text = $"{line.speaker}: {line.text}";
runner.ChoicesChanged += options => menu.Show(options);   // call runner.Choose(option.index)
runner.Ended += reason => menu.Hide();
runner.SetInt("gold", 25);
runner.StartDialogue("start");
```

- **Speakers:** a `DialogueParticipant` with the node's speaker name gets `LineSpoken`.
- **Host code:** derive a `DialogueTask` for Action nodes and task effects. It may finish later.
- **World state:** implement `IDialogueVariableSource` next to the runner; it is asked before each step.
- **Localisation:** set `DialogueWorld.TextResolver`; `textKey` on a node or choice is the key.
- **Debugging:** **Window > AGES > Dialogue > Dialogue Debugger**.
- Sample: **Two characters** (Package Manager > Samples).

Dialogues are edited in the inspector; there is no graph editor. A script reload in Play mode drops a task that is running; call `Abort` and start again.

| What | Licence |
|---|---|
| C# binding in this package (outside any `EpicDerived/` folder) | MIT (`LICENSE.md`) |
| Native library `ages_dialog`, which contains code from an `epic/` folder | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

Royalty and credit terms of the EULA apply to products built with the native library; see `LICENSE-UnrealEngine-EULA.md`.

# Editor tools

| Where | What |
|---|---|
| Window > AGES > Abilities > Ability Debugger | A live actor: attributes with the modifiers behind each value, tags, effects with time left, abilities with activate and cancel, a filtered event log |
| Window > AGES > Abilities > Effect Simulator | Apply effects to a throw-away actor and step or play time, without Play mode |
| Window > AGES > Abilities > Formula Editor | Write a formula, see errors by line and column, try values |
| Window > AGES > Abilities > Tag Manager | Tag tree: add, rename with reference fix-up, remove, find usages, import |
| Inspectors | Cook state, live link errors on the asset that causes them, one-click fixes |
| Scene view | Selected actors show their attributes; the "AGES Abilities" overlay labels all actors |
| Tools > AGES > Abilities > Validate All | Cook and link every asset and check animation clip events |
| Tools > AGES > Abilities > Import Tags / Import Curve Table | Tag lists, tag ini or CSV; curve rows as CSV (`Name,1,2,...`) or JSON |

Batch validation:

```
Unity -batchmode -projectPath . -executeMethod Ages.Ability.EditorTools.Validation.Run
```

It prints `AGES-PASS` or `AGES-FAIL` lines and exits with 1 if anything failed.

## Animation events

Add an event with function `AbilityEvent` to a clip, put `AbilityAnimationEvents` on the Animator's object, and use the string `event:Some.Tag` (a gameplay event to the actor) or `cue:Cue.Tag` (play a cue). The float is the magnitude.

# Ability system overview

## Assets

| Asset | Holds |
|---|---|
| Attribute Schema | Attributes with defaults (optionally scaled by a curve over level), bounds, meta attributes and the rules that consume them |
| Effect Definition | Duration, period, modifiers, executions, stacking, tags, immunity, cues, granted abilities |
| Ability Definition | Activation policy, cost, cooldown, tags, triggers, effects on activate, an optional script |
| Calc Formula | A magnitude, execution, can-apply or meta rule written as a formula, or bound to a `[NativeCalc]` method |
| Curve Table | Named curves over level |
| Cue Library | Which prefab plays each `Cue.*` tag |
| Ability Database | What a world registers when it starts |

An asset cooks to a blob when it is saved. Its id comes from the asset GUID, so renames, moves and hot swaps keep it.

## Runtime

`AbilityWorld` owns one native world. It steps once a frame from the player loop (turn off `autoStep` to step it yourself), runs the frame job through Burst, and delivers events to behaviours, waits, cues and `AbilityActor` components. Every library call has a C# method; calls that change state deliver their events before they return.

`AbilityActor` puts a GameObject in a world. Data-only actors (crowds) are made with `AbilityWorld.CreateActors` and need no GameObject.

## Scripts

```csharp
[Serializable]
public sealed class Dash : AbilityBehaviour
{
    public EffectDefinition speed;

    public override async AbilityTask OnActivate(AbilityContext context)
    {
        var boost = context.ApplyToSelf(speed);
        var wait = await context.WaitDelay(0.4f);
        if (!wait.Ok) return;        // the ability was cancelled
        context.World.Remove(boost.effect);
        context.End();
    }
}
```

Waits: delay, gameplay event, tag added or removed, attribute change, input release, confirm or cancel, effect removed. When the activation ends first, a wait returns with `Ok == false`. Waiting allocates nothing in release code; in debug code the C# compiler allocates one state machine per cast.

## Determinism

The same seed (`AbilityWorldSettings.seed`), the same calls and the same time steps give the same attribute values, also across a hot swap.

## Hot swap

`HotSwap.Request("ability")` (editor) replaces the native library between frames. The package registers its assets into the new image and the worlds carry on.

# animgraph in the Unity Editor

What `docs/EDITOR-UX.md` asks for beyond this page is not built yet. Built and tested state: [`docs/STATUS.md`](../../STATUS.md).

## Assets (`Create > AGES > Animation Core`)

| Asset | What you set | Cook needs |
|---|---|---|
| Blend Profile | Skeleton, mode (time or weight), a factor per bone name | the skeleton |
| Blend Space | Skeleton, one or two axes, a clip and position per sample | the clips, same skeleton |
| Montage | Skeleton, slot names, clip segments, named sections, events, blend settings | clips and profiles |
| Anim Graph | Skeleton, parameters, nodes, state machines, branch filters | everything it refers to |

Clips and skeletons are the `com.twest.ages.anim` assets. Each inspector shows the cook state and a **Cook**
button; cook diagnostics go to the Console with the node, machine and state they are about.

## A graph by hand

Nodes are a list: every input index must be lower than the node that uses it, and the last node must be
**Output**. For a walk/run state machine:

1. Parameter `speed` (Float).
2. Nodes: 0 Clip (walk, Loop), 1 Clip (run, Loop), 2 State Machine (machine 0), 3 Output (input 2).
3. Machine 0: state `walk` (output node 0), state `run` (output node 1). A transition from each to the other,
   duration 0.2, with one condition: `speed` Greater 0.5, and `speed` Less 0.5.
4. **Cook**, add *AGES Graph Animator* to the character, assign the graph, and call
   `SetFloat("speed", 1f)` from a script.

The animator evaluates one character on the main thread in `LateUpdate` and writes bone transforms and,
optionally, root motion. `Play(montage)` plays into the graph's Slot node with that slot name.

## Not built

Graph and state machine editors (Graph Toolkit), blend space and montage timelines, live debugging, undo
checks, validator, sample scene, batched evaluation.

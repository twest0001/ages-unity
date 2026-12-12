# Spike 1: query rounds on the toy world

Question (DESIGN §14, risk 1): how many host batches does a tick need, and should Unity answer queries in host rounds or default to the `phys` provider?

## Decision

**Host rounds stay the default query path**, and a world's two zero values are now:

1. **`speculation = 0` is `PREVIOUS_TICK`** (`AGES_MOVE_SPECULATE_DEFAULT`; `CLEAR` moved from 0 to 2). `CLEAR` is not usable with a tight budget, so it has to be asked for.
2. **`max_query_rounds = 0` is 16** (was 8). At 8, a character's first tick runs out of rounds (it needs 9), and a 12-character world exceeds 8 on 41 of 600 ticks. No measured tick needed more than 16. A budget used only on rare ticks costs nothing on the others.

Typical stairs (20 and 35 cm) need 1.3 batches on average (p95 2 to 3), under the ~4 that DESIGN §14 sets as the point to switch to the provider. A crowded world is worse: with 12 characters the p95 is 9, because a world's batch count is that of its slowest character. The provider needs no host batch in any scenario, so it remains the option for such worlds once `phys` lands.

## What was measured

- Harness: `native/systems/move/tests/core_spike.cpp`; `ctest -R ages_move_core_spike -V` prints the table.
- Runtime and toy world `bfdd272`, simulation `afe7407` (track B), linux release.
- One character per scenario for 150 ticks at 60 Hz, walking forward; then all 12 characters of the test cast for 600 ticks with jumps.
- Each case runs twice: with a budget of 32 rounds (the batches a tick needs) and with 8, the default when measured (budget events).
- A **host batch** is one round trip: `step_range` for all characters, the host answers, `resolve_range`. A **budget event** is one character-tick that ran out of rounds and kept its start state.

| scenario | policy | batches mean | p95 | max | ticks needing > 8 | budget events at 8 | queries/tick |
|---|---|---|---|---|---|---|---|
| flat | CLEAR | 2.03 | 2 | 9 | 1 | 147 | 5.1 |
| flat | PREVIOUS_TICK | 1.06 | 1 | 9 | 1 | 1 | 3.2 |
| flat, jumping | CLEAR | 1.34 | 2 | 9 | 2 | 147 | 2.4 |
| flat, jumping | PREVIOUS_TICK | 1.12 | 1 | 9 | 2 | 2 | 2.0 |
| ramp 30° | CLEAR | 1.63 | 2 | 9 | 2 | 147 | 3.5 |
| ramp 30° | PREVIOUS_TICK | 1.15 | 2 | 9 | 2 | 2 | 2.6 |
| ramp 44° | CLEAR | 1.41 | 2 | 9 | 1 | 147 | 2.6 |
| ramp 44° | PREVIOUS_TICK | 1.09 | 1 | 9 | 1 | 1 | 2.0 |
| ramp 50° (not walkable) | CLEAR | 4.62 | 5 | 9 | 1 | 147 | 14.6 |
| ramp 50° (not walkable) | PREVIOUS_TICK | 1.11 | 1 | 9 | 1 | 1 | 6.8 |
| stairs 20 cm | CLEAR | 2.02 | 2 | 9 | 2 | 147 | 5.1 |
| stairs 20 cm | PREVIOUS_TICK | 1.33 | 3 | 9 | 2 | 2 | 3.9 |
| stairs 35 cm | CLEAR | 1.87 | 2 | 9 | 2 | 147 | 4.7 |
| stairs 35 cm | PREVIOUS_TICK | 1.31 | 2 | 9 | 2 | 2 | 3.6 |
| stairs 45 cm (above step height) | CLEAR | 3.77 | 4 | 9 | 1 | 147 | 13.0 |
| stairs 45 cm (above step height) | PREVIOUS_TICK | 1.11 | 2 | 9 | 1 | 1 | 6.1 |
| ledge | CLEAR | 1.89 | 2 | 9 | 2 | 147 | 4.7 |
| ledge | PREVIOUS_TICK | 1.13 | 1 | 9 | 2 | 2 | 3.1 |
| corner | CLEAR | 7.87 | 9 | 9 | 121 | 147 | 24.3 |
| corner | PREVIOUS_TICK | 1.23 | 3 | 9 | 1 | 1 | 10.0 |
| moving platform | CLEAR | 2.04 | 2 | 9 | 1 | 65 | 7.2 |
| moving platform | PREVIOUS_TICK | 1.05 | 1 | 9 | 1 | 1 | 3.2 |
| 12 characters | CLEAR | 4.68 | 9 | 16 | 63 | 6891 | 35.1 |
| 12 characters | PREVIOUS_TICK | 2.98 | 9 | 16 | 41 | 61 | 32.5 |
| every scenario | provider | 0 | 0 | 0 | 0 | 0 | 0 (answered in the library) |

With the provider the character ends in the same place as with host rounds in every scenario; `ages_move_core_round_invariance` checks that the state blobs are identical.

## Why CLEAR fails with a tight budget

A tick that runs out of rounds keeps its start state, so the next tick asks the same questions. `PREVIOUS_TICK` guesses from the answers the failed tick got and finishes on the next tick. `CLEAR` guesses "no hit" again, so a character whose tick needs 9 rounds never gets past it. That is the 147 of 150 above.

(This runtime originally dropped those answers under `PREVIOUS_TICK` too, with the same result; fixed in `17a59bf` and covered by `ages_move_core_journal`.)

## Limits of these numbers

- The toy world has clean geometry and exact answers. PhysX answers on real level geometry may need more rounds.
- Only batch and query counts were measured, not the time a Unity round trip takes.
- Budget events change results: a re-simulation that needs more rounds than the original tick can diverge if the budget is tight. A budget of 16 leaves margin; the provider has no budget in rounds.

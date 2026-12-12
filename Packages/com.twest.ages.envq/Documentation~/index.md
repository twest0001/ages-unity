# AGES Environment Queries

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Spatial queries in the EQS style (generate points or objects, test and score them, take the best) and AI perception
(sight, hearing, touch, damage, team, prediction and host senses), running in the `ages_envq` native library with
Unity physics and NavMesh answering its questions.

## Quick start

1. `GameObject > AGES > Environment Queries > Query World`: one per scene.
2. Add **Query Entity** to everything queries or senses should see. Its colliders count as the entity.
3. `Create > AGES > Environment Queries > Query`: add options; pick each option's generator and tests.
4. `GameObject > AGES > Environment Queries > Query Tester`, assign the query: every item is drawn with its score,
   in Edit Mode. A cross is a filtered item, a ring the winner.
5. Run it from code:

```csharp
var request = new AgesQueryRequest(query, this).AddContext(threatContext, threat.transform);
world.Run(request, done =>
{
    if (done.Succeeded) goal = done.Best.position;
});
// or: var done = await world.Run(request).Completion;
```

`RunNow` finishes a query inside one call, for tools and tests.

## Queries

- Options are tried in order; the first one that keeps an item gives the result.
- Generators: simple grid, donut, circle, cone, current location, pathing grid, entities, perceived entities,
  composite, context items.
- Tests: distance, dot, trace, overlap, project, pathfinding (and batch), volume, tags, host test.
- Distances are metres, angles degrees. A value can instead name a run parameter (`SetParam`). A parameter the run
  does not set reads as 0 and is listed in `AgesQueryHandle.MissingParams`.
- **Contexts** are named sets of locations. The querier and the current item are built in. For others make a
  `Query Context` asset: it returns the objects with a Unity tag, or subclass it, or pass values with `AddContext`.
- **Volume** tests read `Query Volume Set` components by name.
- **Host tests**: subclass `AgesHostTest`.

## Perception

Add **Perception Listener** next to a Query Entity and give it a `Sense Settings` asset. Subscribe to
`PerceptionUpdated` and `Forgotten`, or read `GetKnown`. Report noises (`AgesNoiseEmitter`,
`AgesPerceptionEvents.ReportNoise`), damage, touch, team sightings and prediction requests through
`AgesPerceptionEvents`. Teams are 0 to 254; 255 is no team. A `Team Table` asset overrides attitudes.

## How a frame runs

The query world steps in `Update`: it pushes entities, runs one perception update (line-of-sight checks as one
`RaycastCommand` batch), then runs queries in rounds. In each round the library lists what it needs to know; traces
and overlaps run as physics command batches, NavMesh calls on the main thread. `navRequestsPerFrame` caps the
latter (default 512): what is over the cap is asked again next frame, so a query is slower, never wrong.

**Keep a querier's own collider off the trace layers.** As in UE 5.9, a trace test ignores the context and the item,
not the querier, so a collider on the querier blocks its own trace tests (a cover query can then pick a point
"hidden" behind the agent itself). Put agents on a layer the trace tests do not include, such as `Ignore Raycast`.

## Debugging

`Window > AGES > Environment Queries > Query Debugger` shows each world's frame cost, the queries and what every
listener knows. Select a listener to draw its sight cone, hearing range and remembered locations.

## Differences to know about

- Physics casts do not report a collider that already overlaps the shape at its start.
- A path's cost is its length: Unity does not report area costs.
- A cast or overlap keeps 8 hits; if all of them are ignored colliders, a ninth is not seen.
- Contexts are read once, when the query starts.
- A navigation projection keeps the nearest NavMesh point only if it lies within the horizontal extent. Where another
  level (a wall top) is nearer than the floor below, the item is dropped.

## Sample

Import the **Environment Queries sample** from the Hub (or Package Manager > Samples), then run `Tools > AGES > Environment Queries > Create Sample Scene` and press Play. The querier looks for cover from a moving threat. The scene is saved under the AGES generated-files folder.

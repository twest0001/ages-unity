# sobj: smart objects

World objects advertise slots that agents find, claim, use and release. The API is `include/ages/ages_sobj.h`. `src/` is AGES's own code (MIT); `epic/` is derived from Unreal Engine and under the UE EULA only (see `docs/SOURCES.md`).

## Known gaps

- **Query speed misses its target.** `query_range` for 1,000 agents over 40,000 slots takes 1.1 to 1.3 ms (release, one thread); the target is 1 ms. Accepted for now, with no change to the data layout. The `sobj query speed` test prints a warning when the target is missed; it does not fail.
- **No claim priority override.** A claimed slot cannot be taken over by a more important claimer: the first claim holds until it is released or invalidated.
- **Templates are per context, not per world.** Every world of a context shares one set of templates. A host registers them into a fresh context before `state_load`.

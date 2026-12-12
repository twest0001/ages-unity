# Ephem: design (ages_ephem)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **ephem**. Celestial ephemeris (sun, moon, planets, star frame) and a day cycle (clock, daylight saving, keyframed channels, blend volumes). It ships with `sky`.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**, fetched file by file into the local UE 5.9.0 source tree.

| Header | Who | What it is |
|---|---|---|
| `native/systems/ephem/include/ages/ages_ephem.h` | public ABI (our code, MIT) | PODs and the function table |
| `native/systems/ephem/epic/internal/ages/epic/ages_ephem_epic.h` | internal, derived (EULA only) | C declarations of the ported algorithms |

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Name | `ephem`: `ages_ephem`, package `com.twest.ages.ephem` |
| Shape | One handle, `ages_ephem`: an observer, a date, a clock, DST rules, channels and modifiers. A level normally has one. |
| Sun solvers | Two. `FULL` (VSOP87 + precession + nutation + aberration, as CelestialVault) and `FAST` (the NOAA calculator, as SunPosition). Moon and planets always use VSOP87. |
| Day cycle | We port DaySequence's **clock and blend rules**, not its Sequencer base. Animated properties become **channels**: keyframed float curves over the day, evaluated natively; the host applies the values. |
| Coordinates | Directions come out in the **host's space** (`ages_space`): north = `forward` turned by `north_offset` towards `right` (east). The star frame comes out as three basis vectors, not a quaternion, because equatorial → left-handed host space is a reflection. |
| Time | The host owns real time and passes `dt`. The library keeps game time, so saves and replays are exact. |
| Threads | MAIN / READ / ANY. One RANGE entry, `stars_transform` (large catalogues). No threads of its own. |
| Determinism | Same platform: yes. **`AGES_CAP_DETERMINISTIC` is not set**: VSOP87 uses the C library's double `cos`, which differs between glibc and MinGW. Netcode hosts sync the clock, not the sun vector. |
| Dependencies | `ages_core`, the loader, `gen_bindings.py`. No link to `sky`: the host drives lights that `sky` already reads. |

## 1. What is ported

| UE 5.9 file (under `Engine/Plugins/`) | What we take | Our file (`native/systems/ephem/epic/`) |
|---|---|---|
| `Runtime/CelestialVault/Source/CelestialVault/Private/CelestialMaths.cpp`, `Public/CelestialMaths.h` | Julian date ↔ calendar, sidereal times, leap seconds, VSOP87 time, Earth rotation angle, WGS84 observer position, nutation (2000B, 6 terms), precession, aberration, RA/Dec of bodies, magnitudes, moon age and illuminated fraction, constants | `ephem_time.c`, `ephem_astro.c` |
| `.../Private/VSOP87.cpp`, `Public/VSOP87.h`, `Public/VSOP87/VSOP87A_Common.h` | Series evaluation (position and velocity), Moon from Earth and Earth–Moon barycentre | `ephem_vsop87.c` |
| `.../Public/VSOP87/VSOP87A_{Mercury,Venus,Earth,Emb,Mars,Jupiter,Saturn,Uranus,Neptune}.h` | Coefficient tables and truncation counts, unchanged apart from the header | `tables/vsop87a_*.h` |
| `.../Private/DaylightSavings.cpp`, `Public/DaylightSavings.h` | Nth / last / fixed weekday rules, the in-range test | `ephem_dst.c` |
| `.../Private/CelestialVaultDaySequenceActor.cpp` (`ComputeSunInfo*`, `ComputeMoonInfo*`, `GetPlanetaryBodyInfo*` only) | Which solver options each body uses (Moon without light-time correction), manual moon age and offset overrides | `ephem_astro.c` |
| `Runtime/SunPosition/Source/SunPosition/Private/SunPosition.cpp` | NOAA solar position, refraction, sunrise / sunset / solar noon | `ephem_sun_noaa.c` |
| `.../CelestialMaths.cpp` (`BVtoLinearColor`), with `Engine/Source/Runtime/Core/Private/Math/Color.cpp` (`MakeFromColorTemperature`) | Star colour from the B-V index | `ephem_color.c` |
| `Experimental/DaySequence/Source/DaySequence/Private/DaySequenceActor.cpp` (time functions) | Day length vs. real time per cycle, initial and current time of day, wrap, interpolation curve ("apparent time"), static time override | `ephem_daycycle.c` |
| `.../Private/DaySequenceStaticTime.{h,cpp}` | Priority-group blending of time overrides, shortest path around the clock, winding state | `ephem_daycycle.c` |
| `.../Private/DaySequenceModifierComponent.cpp` (blend weight only) | Global / volume / time modes, signed-distance weight, timed ramp | `ephem_daycycle.c` |
| `.../Private/ProceduralSequences/{Sine,SunAngle,SunPosition}Sequence.cpp` | Sine and linear sun-angle channels; the sun-position channel is the FAST solver | `ephem_daycycle.c` |

### 1.1 UE behaviour we change (each one gets a comment in the file and a test)

| UE behaviour | Ours |
|---|---|
| Southern-hemisphere DST only tests `[start(year), end(year+1)]`, so January in Sydney is reported as **not** daylight time | Also test `[start(year-1), end(year)]` |
| `SunPosition.cpp` takes the Julian date of the local clock reading | Use UT, as the NOAA calculator; the original misses its own reference table by up to 0.11 degrees |
| `SunPosition.cpp` divides the third refraction term by 3600 twice | Keep (the error is under 0.001"), so results match UE's test table |
| Sun position reports elevation `+180` to suit UE rotators | Report plain elevation |
| `JulianDateToUTCDateTime` can round to 1000 ms | Carry into the next second |
| Moon age is a mean synodic month from a 2025 new moon | Keep; documented as approximate (about ±14 h) |
| The sun and moon are placed in the sky by their geocentric RA/Dec | Use the position seen by the observer (differs by up to about 1 degree for the moon); `AGES_EPHEM_OBSERVER_GEOCENTRIC` gives the original's. The manual moon offset still adds to the sun's geocentric RA/Dec, as the original does |
| A static-time modifier at weight 0 still counts in its priority group's average weight and time | Zero-weight modifiers do not vote |
| The NOAA calculator uses the Gregorian calendar for every date | Julian calendar before 1582-10-05, as the full solver |
| The leap-second table is hard-coded | Keep; `ages_ephem_desc.leap_seconds_override` lets a host supply a newer value |

### 1.2 Left out, and why

| Left out | Why |
|---|---|
| Sequencer / MovieScene base of DaySequence (`DaySequence.cpp`, `DaySequencePlayer`, tracks, bindings, director, spawn register, procedural builder) | Row 37 (`cine`) territory, UObject bound. Channels cover the day cycle's use of it. |
| Replication and multicast, cheat manager, camera modifier, subsystem | Engine glue. Netcode syncs `time_hours` and the date. |
| `CelestialVaultEditor`, `DaySequenceEditor` | UE editor code; our tools are in §5 |
| `CelestialVaultDaySequenceActor` mesh, material and component code | Rendering belongs to the host |
| `ViewportCameraProvider`, ECEF / georeference transforms (`GetEarthCenterTransform*`) | We only need the observer's north/east/up frame, which `ages_space` gives |
| Epic's content assets (Milky Way, moon and planet textures, sky meshes) | Not code; Epic content is not shipped |
| **Star catalogue data** (HYG database) | **CC BY-SA 4.0 (share-alike): never shipped.** We ship the transform and colour code; the user supplies a CSV. |
| Fictional planet textures | CC BY / mixed |

## 2. Third-party and legal

- No `.tps` file in the three plugins.
- `Resources/Credits.txt`: the VSOP87 code was adapted from Greg Miller's `vsop87-multilang` (released to the public domain by its author). The VSOP87 theory is by the Bureau des Longitudes (public scientific data). Algorithms follow Meeus, Kaplan (USNO) and Hilton (USNO). Credit them in `NOTICE.md`.
- Ported files keep Epic's header under the AGES derived-file header (ARCHITECTURE §1a). Tables are derived files too.
- No known patents: classical astronomy.
- Names: no Epic product names (`CelestialVault`, `DaySequence` appear only in docs and `Original:` lines).

## 3. The C ABI

Full contract in `ages_ephem.h`. Summary:

| Group | Calls | Class |
|---|---|---|
| Pure astronomy | `julian_from_utc`, `utc_from_julian`, `sidereal_time`, `bodies_at`, `sun_events`, `is_dst`, `star_color` | ANY |
| Stars | `stars_transform` (RA/Dec/magnitude in, equatorial unit vector, colour and brightness out) | RANGE |
| Instance | `create`, `destroy`, `set_observer`, `set_date`, `set_clock`, `set_dst`, `get_*` | MAIN / READ |
| Per frame | `advance(dt)`, `evaluate(frame)`, `sample_channels(ids, values)` | MAIN / MAIN / READ |
| Day cycle | `channel_set`, `channel_remove`, `modifier_set`, `modifier_remove`, `modifiers_update(inputs)` | MAIN |

**Frame order.** `modifiers_update` (distances this frame) → `advance(dt)` → `evaluate(&frame)` → `sample_channels`. Static-time blending and modifier ramps change only in `advance`, so `evaluate` and `sample_channels` are repeatable.

**Dates and times.** `ages_ephem_date` is a plain calendar date. The clock's time of day is **local civil time** in "game hours" on a day of `day_length_hours` (24 for a real day). UTC = local − `utc_offset_hours` − (DST ? 1 : 0). With `AGES_EPHEM_CLOCK_ADVANCE_DATE`, passing midnight moves to the next date.

**State** (schema 1): one required chunk, `EPHI`, holding the handle pool and then, per instance, desc, observer, date, clock, DST, moon, static-time blend state, time curve, channels, and modifiers with their blend state (`src/ephem_state.cpp`). Handles survive a hot-swap.

**Limits:** 16 instances, 256 channels, 64 modifiers and 32 channel overrides per modifier, 1024 keys per curve.

## 4. Unity binding (`com.twest.ages.ephem`)

| Type | What it does |
|---|---|
| `AgesEphemWorld` (component) | Owns the handle; observer, date, clock; rotates the sun and moon `Light`s; scales moon intensity by illuminated fraction; publishes `Frame` and `OnFrame` |
| `AgesDayProfile` (ScriptableObject) | A list of channels: target binding + `AnimationCurve`, cooked to native keys |
| `AgesDayBinding` | Built-in targets: light intensity / colour / temperature, ambient intensity, fog density, volume weight, material float, `UnityEvent<float>` |
| `AgesDayModifier` (component) | Global, volume (uses its colliders) or time mode; priority, blend distance and time, optional fixed time, channel overrides |
| `AgesSkyDome` (component) | Moon billboard, star points from a user CSV (`AgesStarCatalog`), planet points |

- `Runtime/Generated/` from `gen_bindings.py`. No `EpicDerived/` C#: the binding holds no ported code.
- **With `sky`:** `sky` reads Unity's directional lights, so rotating them is the whole integration. No assembly reference.
- **Axes:** the package passes Unity's `ages_space` through the core binding; the library does the mapping.

## 5. Editor tools (`docs/EDITOR-UX.md`; use `com.twest.ages.editor` controls)

| Tool | Where | Content |
|---|---|---|
| **Day Cycle** window | `Window/AGES/Day Cycle` | `TimelineStrip` scrubber (sunrise, noon, sunset pins), date and location picker with city presets, `PlotView` of sun and moon elevation over the day, channel list with curve fields, issue list with fixes |
| Inspectors | `AgesEphemWorld`, `AgesDayProfile`, `AgesDayModifier`, `AgesStarCatalog` | `AgesInspector`; DST rules drawn as sentences ("2nd Sunday of March") |
| Scene view | overlay + gizmos | time-of-day slider overlay; sun and moon path arcs, north arrow, modifier volumes with blend shell |
| Debugger | `Window/AGES/Day Cycle Debugger` | Julian date, sidereal time, body table, modifier weights, library status chip |
| Create menu | `Assets/Create/AGES/Day Profile`, `GameObject/AGES/Day Cycle` | the object menu adds world, sun and moon lights |

**Validation with fix buttons:** no sun light assigned; two worlds in a scene; latitude out of range; a modifier volume with no collider; a channel with no binding; sun light shadows off.

## 6. Tests and validator

Native ctests (`native/systems/ephem/tests/`):

| Test | Checks |
|---|---|
| `time_roundtrip` | calendar ↔ Julian across 1500–2200, including the 1582 gap and month ends; JD 2451545.0 = 2000-01-01 12:00 |
| `sidereal` | GMST at J2000 ≈ 280.4606° (±0.01°); GAST − GMST under 0.006° |
| `sun_fast_table` | every row of UE's `TestCalculator` table (SunPosition.cpp), within 0.02° |
| `sun_full_vs_fast` | the two solvers agree within 0.05° from 1950 to 2050 |
| `vsop_ranges` | Earth–Sun 0.983–1.017 AU, Moon 356 000–407 000 km, planet distances in range |
| `moon_phase` | age 0 at the reference new moon, illumination 0.5 at quarter |
| `dst_rules` | US 2026 (8 March, 1 November), EU 2026 (29 March, 25 October), Sydney January 2026 is DST |
| `clock` | pause, rate, midnight wrap, date advance, `dt` split invariance |
| `modifiers` | signed-distance weight, ramp, priority groups, shortest path around midnight |
| `space_invariance` | Z-up right-handed and Y-up left-handed hosts give the same directions in compass terms |
| `star_precession` | a J2000 star precesses by the standard annual rates |
| `state_roundtrip`, `fuzz_state` | save/load equality; corrupt blobs are rejected |

Unity validator: `Ages.Ephem.Editor.AgesEphemValidation.Run` (batch), printing `AGES-PASS ephem <item>` / `AGES-FAIL`: loads the library, compares `layout_dump` sizes, builds a sample scene, checks the sun is up at noon and down at midnight at latitude 45, that a modifier changes a channel, and that no errors were logged.

## 7. Risks

| Risk | Mitigation |
|---|---|
| UE matrices are row-vector (`v * M`); a transposed precession or nutation matrix gives errors of arc-minutes that look plausible | `sun_full_vs_fast` and a comparison of a J2000 pole with its of-date value in `astro` tests |
| Table size (about 40 000 terms, ~1 MB in the binary) and compile time | one translation unit includes the tables; `const` data, no relocations except the block pointers |
| `FULL` Earth + Moon cost per frame (thousands of cosines) | the Earth's state is cached by Julian date, so a stopped clock costs less (quantising to 1 s of game time is a later option); `accuracy` setting selects truncation |
| Low value without `sky` | the samples use `sky` |

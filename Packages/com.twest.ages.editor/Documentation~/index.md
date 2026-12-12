# AGES Editor Kit

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

**AGES hub** (Window > AGES > Hub, Shift+Alt+H):
- **Licence:** the fork notice, whether the Unreal Engine EULA is accepted for this project, "Review and accept…" (opens Tools > AGES > About), and the player-build gate.
- **Hot-swap:** loader state, watching `native/out/<preset>/`, the preset, Swap all now, Swap history, Configure plugins.
- **Installed systems:** every `com.twest.ages*` package with its version, each native library (loaded or not, build id, generation, memory, dev build waiting, last swap, Swap now / Revert / History) and its tools.
- **Native log:** messages from the loader and the libraries, filterable.

Settings: Preferences > AGES (per user) and Project Settings > AGES (per project).

For package authors, see `controls.md` and the repository's `docs/EDITOR-UX.md`.

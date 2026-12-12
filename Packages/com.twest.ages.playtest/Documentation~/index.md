# AGES Playtest Kit

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Everything for playtesting with friends, at every stage of a game. Nothing in it is specific to one game.

## Quick start

1. **GameObject > AGES > Playtest Kit > Playtest Kit** (or the Hub's Set up button). Optionally assign the player as **Subject**.
2. Press Play. **F3** fps display, **F8** bug report, **F7** feedback, plus a small Feedback button in the corner.
3. **Window > AGES > Playtest Kit > Playtest Kit** has the rest: local copies, where reports go, builds for testers and results.

In a build, the kit starts by itself when `ages-playtest.json` or `ages-build.json` is in `StreamingAssets` (the build script writes both) or when the game is started with `-ages-playtest`. In the editor it runs only when the component is in the scene.

## Local copies for co-op

**Local copies for co-op testing** starts 2 to 4 copies of a built game. **Build for this PC** makes a development build; **Launch copies** starts them with `-ages-playtest -ages-copy N -ages-copies M -ages-port P -ages-autostart` and a window size that tiles on a 1080p screen. **Stop copies** closes only the copies started from the window.

A game reads which copy it is:

```csharp
if (PlaytestInstance.IsMultiCopy && PlaytestInstance.AutoStart)
{
    if (PlaytestInstance.IsHost) StartHost(PlaytestInstance.Port);
    else StartClient(PlaytestInstance.Address, PlaytestInstance.Port);
}
```

The kit tiles the windows, mutes copies after the first and gives each copy its own report and telemetry folder (`AgesPlaytest-copy2`, ...). The window also shows whether **Multiplayer Play Mode** (`com.unity.multiplayer.playmode`) is installed, with **Open** or **Install**; that package runs virtual players inside the editor without a build, which suits quick iteration, while copies suit testing a real build.

## The HUD

**F3**: fps, 1% low fps, last and worst frame time, memory (total, managed, peak), build id, copy number, and the clip buffer when AGES Clips is present, with a bar graph of the last 300 frames (green up to 17 ms, yellow up to 33 ms, red above).

## Bug report (one key)

**F8** saves a folder in the game's data folder under `AgesPlaytest/reports/<build>_<time>_bug/`:

| File | Content |
|---|---|
| `report.json` | the note the tester types, build id, session id, scene(s), player position (the Subject, `Playtest.PositionProvider`, or the camera), camera, current job and checkpoint, session length, fps summary, memory, graphics API, GPU, CPU, system memory, resolution, quality level, OS, Unity and game version, and `Playtest.ExtraContext` lines |
| `screenshot.png` | the frame, without the kit's window |
| `log.txt` | the last 400 log lines with user names and home folders removed |
| `clip.mp4` | the last 30 seconds (with AGES Clips; recorded automatically unless `recordClips` is off) |
| `telemetry.json` | the session so far, only if the tester agreed to session numbers |

Then a window lets the tester add a note and press **Send to the developers** or **Keep on my PC**.

## Feedback and survey

**F7** or the corner button: a category (bug, idea, praise, other), a text box and an optional screenshot. When the game is closed, a survey asks three things (fun 1 to 5, what was confusing, what made you laugh); **Skip** is always there, sessions under `surveyMinSeconds` (default 120) are not asked, and the editor is never blocked unless **Survey in editor** is on. A game closes through the same sequence with `Playtest.EndSession()`.

## Where reports go

Set in the Playtest window, **Where reports go**. Values are saved in your own config file (`~/.config/ages-playtest/endpoint.json`, `%APPDATA%\ages-playtest\endpoint.json`, or `AGES_PLAYTEST_CONFIG`), never in the project, and the environment variables `AGES_PLAYTEST_WEBHOOK`, `AGES_PLAYTEST_ENDPOINT` and `AGES_PLAYTEST_TOKEN` win over the file. The build script copies them into the **build's** `StreamingAssets/ages-playtest.json` only. The repository's `.gitignore` and `scripts/release_check.sh` reject endpoint files and webhook addresses, and a test fails if an `ages-playtest*.json` is in the project.

1. **Discord webhook** (first choice): in your server, Channel settings > Integrations > Webhooks > New Webhook > Copy Webhook URL. Each report becomes one message: an embed (kind, text, build, session, length, scene, position, job, fps, memory, machine) with the files attached (report.json, screenshot, log, clip). Mentions are switched off, so typed text cannot ping anyone. The upload limit is `maxUploadMiB` (default 8); files that do not fit are named in the message and stay on the tester's PC. A webhook address inside a build can be read by anyone who has the build: use a channel you can throw away and delete the webhook after the playtest, or use the receiver below.
2. **Self-hosted receiver** (optional): `Tools~/receiver/playtest_receiver.py`, standard library only: `AGES_PLAYTEST_TOKEN=<secret> python3 playtest_receiver.py --port 8787 --store ./playtest-data`. It checks the bearer token, limits request size and reports per minute, stores each report under `<store>/<build id>/<time>_<kind>_<id>/` and copies telemetry to `<store>/telemetry/`. Put it behind HTTPS (a reverse proxy or a tunnel). `python3 test_receiver.py` runs its tests.

A failed upload leaves the report on disk; the kit retries unsent reports at the next start. Errors never print the address.

## Telemetry (opt-in)

On the first start the game asks once if it may keep **session numbers**. Only with a yes the kit records, and writes `AgesPlaytest/telemetry/<build>_<session>.json` every 30 seconds and when the game closes:

- session length, scenes and time in each, the last scene, checkpoint, job and a 10 m grid cell of the position where the tester quit,
- jobs: started, completed, failed, deaths and time per job,
- fps: average, 1% low, minimum, share of frames over 33 ms; peak memory,
- counts of bug reports and feedback, and the survey fun answer.

A random session id is the only identifier. With a yes and an endpoint, a session summary is also uploaded when the game closes. The game fills in the numbers:

```csharp
Playtest.Checkpoint("Harbor street, prep");
Playtest.JobStarted("Board windows");
Playtest.Death();                              // counts for the current job
Playtest.JobEnded("Board windows", success: false);
Playtest.ExtraContext = () => new[] { new KeyValuePair<string, string>("storm", "category 2") };
Playtest.SetSubject(player.transform);
```

All of these do nothing when the kit is not running. **What testers sent** in the window adds up a folder of telemetry files: sessions, average length and fun, where players quit, fails per job, fps.

## No personal data

Reports hold what the tester typed plus technical facts: build id, random session id, scene, position, graphics card, system memory, OS family, resolution. No user name, no machine name, no account, no IP address stored by the kit. Log lines pass through a redaction step (home folders, user name, e-mail addresses, webhook addresses and tokens). The first start explains this to the tester, and the README in every playtest build repeats it.

## Playtest builds

**Build playtest builds** in the window, or from a shell:

```bash
Packages/com.twest.ages.playtest/Tools~/build_playtest.sh --project . --unity ~/Unity/Hub/Editor/6000.7.0f1/Editor/Unity \
    --targets windows,linux --out Builds/Playtest --title "Playtest 3"
```

For every platform it writes `Builds/Playtest/<build id>/<game>-<build id>-<platform>/` with the player, `README-PLAYTEST.txt` for testers, and in `<game>_Data/StreamingAssets` the `ages-build.json` (build id, commit, time) and `ages-playtest.json` (your endpoint and options). Then it packs a `.zip` (Windows) and a `.tar.gz` (Linux, keeps the executable bit; a `.zip` with a chmod note if `tar` is missing), and a `steam/` folder with `app_build.vdf`, one depot file per platform and `upload_steam.sh` for steamcmd (Steam Playtest is a normal Steam build of a playtest app: fill in the app and depot ids, then run the script with `STEAM_USER` set). The build id is `yyyyMMdd-HHmm-<commit>` plus `-dirty` for uncommitted changes, or `--build-id`, or `AGES_PLAYTEST_BUILD_ID`. Building Windows from Linux (or the reverse) needs that platform's Unity build support module; a missing module is reported and skipped. `UNITY_WRAPPER="nice -n 10"` runs Unity through a wrapper.

## Editor tools

- **Window > AGES > Playtest Kit > Playtest Kit**: local copies, endpoint (with **Send a test message**), builds, results.
- Inspector for the kit with Fix buttons (use the Player object, open the window); **Tools > AGES > Playtest Kit > Open Playtest Data Folder** and **Build Playtest Builds**.
- The Hub's Set up button adds the kit to the open scene.

## Tests

`Tests/Editor/PlaytestTests.cs`: redaction, config files and environment, copy arguments, launching and stopping three fake copies, frame statistics, telemetry (jobs, fails, quit place, consent), the aggregate, the Discord message (valid JSON, no mentions, size limits), file selection by size, real uploads to a local server in Discord and receiver form (multipart parts, token, retry state, no address in errors), build id and build files (config, Steam files, README) and the editor audit. `Tools~/receiver/test_receiver.py` tests the receiver.

## Self-test and build options

- `--scenes "A.unity,B.unity"` on `Tools~/build_playtest.sh` (or `-playtestScenes` on the CLI) picks the scenes to build; without it the scenes in Build Settings are used.
- Start a built player with `-ages-selftest` to send a bug report, feedback, a survey and a session file to the configured endpoint. It logs `AGES-PASS playtest.selftest` or `AGES-FAIL ...` and exits 0 or 1. Use it against `Tools~/receiver/playtest_receiver.py` before sending a build to friends.
- Player builds are blocked until the Unreal Engine EULA is accepted in Tools/AGES/About; accept it before running the build script. For automated test builds in a throwaway copy of a project only, `--allow-unaccepted-test-build` switches the block off for that one run (the setting is put back afterwards, nothing is recorded as accepted, and the script says so). Never use it for a build that goes to testers.
- Windows builds need the Windows build support module for your Unity install. On Linux a Windows build can be started with Proton (`proton run SmokeGame.exe -batchmode -nographics -ages-selftest`).

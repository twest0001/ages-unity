#!/usr/bin/env bash
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
# Makes Windows and Linux playtest builds with a build id, ready for Steam Playtest or a zip link.
#
#   build_playtest.sh --project <Unity project> [--unity <Unity executable>] [--targets windows,linux]
#                     [--out Builds/Playtest] [--name <game name>] [--title "Playtest 3"] [--build-id <id>]
#                     [--config <endpoint.json>] [--steam-app <id> --steam-depot-windows <id> --steam-depot-linux <id>]
#                     [--scenes "Assets/A.unity;Assets/B.unity"] [--development] [--no-zip] [--graphics]
#                     [--allow-unaccepted-test-build]
#
#   --allow-unaccepted-test-build is for automated test builds in a throwaway copy of a project. It switches off the AGES
#   "block player builds until the EULA is accepted" setting for this one run (the build only logs a notice), then puts the
#   setting back. It never records acceptance. Builds made this way are not for testers: accept the EULA in Tools/AGES/About.
# The endpoint (Discord webhook or receiver address and token) is never taken from the project. It comes from the environment
# (AGES_PLAYTEST_WEBHOOK, AGES_PLAYTEST_ENDPOINT, AGES_PLAYTEST_TOKEN) or from --config, by default ~/.config/ages-playtest/endpoint.json
# (%APPDATA%\ages-playtest\endpoint.json on Windows). The values are written only into the built game's StreamingAssets/ages-playtest.json.
# To run Unity through a wrapper (a lock, nice), set UNITY_WRAPPER, for example UNITY_WRAPPER="nice -n 10".
set -euo pipefail

project=""; unity="${UNITY:-}"; targets="windows,linux"; out="Builds/Playtest"; name=""; title=""; build_id=""; config=""
scenes=""; steam_app=""; steam_win=""; steam_lin=""; dev=0; zip=1; graphics=0; unaccepted=0
while [ $# -gt 0 ]; do
    case "$1" in
        --project) project=$2; shift 2 ;;
        --unity) unity=$2; shift 2 ;;
        --targets) targets=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        --name) name=$2; shift 2 ;;
        --title) title=$2; shift 2 ;;
        --build-id) build_id=$2; shift 2 ;;
        --config) config=$2; shift 2 ;;
        --steam-app) steam_app=$2; shift 2 ;;
        --steam-depot-windows) steam_win=$2; shift 2 ;;
        --steam-depot-linux) steam_lin=$2; shift 2 ;;
        --scenes) scenes=$2; shift 2 ;;
        --development) dev=1; shift ;;
        --no-zip) zip=0; shift ;;
        --graphics) graphics=1; shift ;;
        --allow-unaccepted-test-build) unaccepted=1; shift ;;
        -h|--help) sed -n '2,17p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done
[ -n "$project" ] || { echo "--project is required" >&2; exit 2; }
[ -d "$project/Assets" ] || { echo "not a Unity project: $project" >&2; exit 2; }
[ -n "$unity" ] || { echo "give --unity <path to the Unity editor> or set UNITY" >&2; exit 2; }
[ -x "$unity" ] || { echo "Unity editor not found or not executable: $unity" >&2; exit 2; }

args=(-batchmode -projectPath "$project" -executeMethod Ages.Playtest.Editor.PlaytestBuildCli.Build
      -logFile "$project/Logs/playtest-build.log" -playtestTargets "$targets" -playtestOut "$out")
[ $graphics = 1 ] || args+=(-nographics)
[ -z "$name" ] || args+=(-playtestName "$name")
[ -z "$title" ] || args+=(-playtestTitle "$title")
[ -z "$build_id" ] || args+=(-playtestBuildId "$build_id")
[ -z "$config" ] || args+=(-playtestConfig "$config")
[ -z "$steam_app" ] || args+=(-steamApp "$steam_app")
[ -z "$steam_win" ] || args+=(-steamDepotWindows "$steam_win")
[ -z "$steam_lin" ] || args+=(-steamDepotLinux "$steam_lin")
[ -z "$scenes" ] || args+=(-playtestScenes "$scenes")
[ $dev = 0 ] || args+=(-playtestDevelopment)
[ $zip = 1 ] || args+=(-playtestNoZip)

mkdir -p "$project/Logs"
if [ $unaccepted = 1 ]; then
    gate="$project/ProjectSettings/AgesSettings.json"; saved=""
    [ ! -f "$gate" ] || saved=$(cat "$gate")
    restore_gate() { if [ -n "$saved" ]; then printf '%s' "$saved" > "$gate"; else rm -f "$gate"; fi; }
    trap restore_gate EXIT
    printf '{\n  "blockBuildsUntilAccepted": false\n}\n' > "$gate"
    echo "NOTICE: building without recorded EULA acceptance (test build only). Do not hand this build to testers." >&2
fi
# shellcheck disable=SC2086
${UNITY_WRAPPER:-} "$unity" "${args[@]}" && status=0 || status=$?
grep -E "AGES-(PASS|FAIL) playtest.build|\[ages:playtest\]" "$project/Logs/playtest-build.log" | sed 's/^/  /' || true
if [ $status -ne 0 ]; then echo "playtest build failed (exit $status); see $project/Logs/playtest-build.log" >&2; exit $status; fi
echo "playtest build finished: $(cd "$project" && cd "$out" 2>/dev/null && pwd || echo "$out")"

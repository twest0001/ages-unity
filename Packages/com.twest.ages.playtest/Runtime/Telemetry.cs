// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Ages.Playtest
{
    [Serializable] public sealed class SceneVisit { public string scene; public float seconds; public int visits; }

    [Serializable]
    public sealed class JobStat
    {
        public string job;
        public int started, completed, failed, deaths;
        public float seconds;
        public float averageSeconds;
        [NonSerialized] public float openSince = -1f;
    }

    [Serializable] public sealed class TelemetryEvent { public float t; public string name; public string detail; }

    /// <summary>What one playtest session produced. Written as JSON, only after the tester agreed to share session statistics.</summary>
    [Serializable]
    public sealed class TelemetryData
    {
        public int schema = 1;
        public string buildId, sessionId, platform, startedUtc;
        public float lengthSeconds;
        public bool ended;
        public string quitScene = "", quitCheckpoint = "", quitJob = "";
        public int quitCellX, quitCellZ;
        public FpsSummary fps;
        public float peakMemoryMiB;
        public int bugReports, feedbacks;
        public int surveyFun; // 0 = not answered
        public List<SceneVisit> scenes = new List<SceneVisit>();
        public List<JobStat> jobs = new List<JobStat>();
        public List<TelemetryEvent> events = new List<TelemetryEvent>();
    }

    /// <summary>Collects the telemetry of this session: length, where the tester quit, deaths and fails per job, fps. Nothing is recorded without consent.</summary>
    public sealed class TelemetryRecorder
    {
        public const float CellSize = 10f;
        const int MaxEvents = 300;

        public TelemetryData Data { get; } = new TelemetryData();
        public bool Enabled { get; set; }
        readonly float _start;
        string _scene = "";
        float _sceneSince;
        string _checkpoint = "";
        string _currentJob = "";
        Vector3 _position;
        bool _hasPosition;

        public TelemetryRecorder(string buildId)
        {
            _start = Time.realtimeSinceStartup;
            Data.buildId = buildId;
            Data.sessionId = Guid.NewGuid().ToString("N").Substring(0, 12);
            Data.platform = Application.platform + " " + SystemInfo.operatingSystemFamily;
            Data.startedUtc = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ");
        }

        float Now => Time.realtimeSinceStartup - _start;

        public string CurrentCheckpoint => _checkpoint;
        public string CurrentJob => _currentJob;

        public void SceneChanged(string scene)
        {
            if (!Enabled) { _scene = scene; return; }
            CloseScene();
            _scene = scene; _sceneSince = Now;
            Event("scene", scene);
        }

        void CloseScene()
        {
            if (string.IsNullOrEmpty(_scene)) return;
            var v = Data.scenes.Find(s => s.scene == _scene);
            if (v == null) { v = new SceneVisit { scene = _scene }; Data.scenes.Add(v); }
            v.seconds += Mathf.Max(0f, Now - _sceneSince);
            v.visits++;
            _sceneSince = Now;
        }

        public void Checkpoint(string label)
        {
            _checkpoint = label ?? "";
            if (Enabled) Event("checkpoint", label);
        }

        public void SetPosition(Vector3 p) { _position = p; _hasPosition = true; }

        JobStat Job(string name)
        {
            var j = Data.jobs.Find(x => x.job == name);
            if (j == null) { j = new JobStat { job = name }; Data.jobs.Add(j); }
            return j;
        }

        public void JobStarted(string name)
        {
            _currentJob = name;
            if (!Enabled) return;
            var j = Job(name); j.started++; j.openSince = Now;
            Event("job-start", name);
        }

        public void JobEnded(string name, bool success)
        {
            if (_currentJob == name) _currentJob = "";
            if (!Enabled) return;
            var j = Job(name);
            if (success) j.completed++; else j.failed++;
            if (j.openSince >= 0f) { j.seconds += Now - j.openSince; j.openSince = -1f; }
            int finished = j.completed + j.failed;
            j.averageSeconds = finished > 0 ? j.seconds / finished : 0f;
            Event(success ? "job-done" : "job-fail", name);
        }

        public void Death(string job = null)
        {
            if (!Enabled) return;
            Job(string.IsNullOrEmpty(job) ? (string.IsNullOrEmpty(_currentJob) ? "(none)" : _currentJob) : job).deaths++;
            Event("death", job);
        }

        public void Event(string name, string detail = null)
        {
            if (!Enabled) return;
            if (Data.events.Count >= MaxEvents) return;
            Data.events.Add(new TelemetryEvent { t = Mathf.Round(Now * 10f) / 10f, name = name, detail = detail });
        }

        /// <summary>Fills the figures that depend on the end of the session and returns the data.</summary>
        public TelemetryData Snapshot(FrameStats frames, bool ended)
        {
            var d = Data;
            d.lengthSeconds = Mathf.Round(Now);
            d.ended = ended;
            d.quitScene = _scene; d.quitCheckpoint = _checkpoint; d.quitJob = _currentJob;
            if (_hasPosition) { d.quitCellX = Mathf.FloorToInt(_position.x / CellSize); d.quitCellZ = Mathf.FloorToInt(_position.z / CellSize); }
            if (frames != null) { d.fps = frames.Summary(); d.peakMemoryMiB = Mathf.Round(frames.PeakMemoryMiB); }
            return d;
        }

        /// <summary>Closes the open scene so its time counts, then returns the JSON text.</summary>
        public string ToJson(FrameStats frames, bool ended)
        {
            if (Enabled) CloseScene();
            return JsonUtility.ToJson(Snapshot(frames, ended), true);
        }

        /// <summary>The JSON of the session so far without closing the open scene.</summary>
        public string ToJsonNow(FrameStats frames, bool ended = false) => JsonUtility.ToJson(Snapshot(frames, ended), true);

        public string Write(FrameStats frames, bool ended)
        {
            if (!Enabled) return null;
            string folder = PlaytestPaths.Telemetry;
            Directory.CreateDirectory(folder);
            string path = Path.Combine(folder, Data.buildId + "_" + Data.sessionId + ".json");
            // scene time is closed only for the final write, so repeated autosaves do not count the scene twice
            string json = ended ? ToJson(frames, true) : JsonUtility.ToJson(Snapshot(frames, false), true);
            File.WriteAllText(path, json);
            return path;
        }
    }
}

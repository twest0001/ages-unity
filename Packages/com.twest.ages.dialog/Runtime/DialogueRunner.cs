// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Dialog
{
    public struct DialogueLine
    {
        public ulong assetId;
        public uint nodeId;
        public string speaker;   // the participant's display name, else the speaker name
        public string text;
        public uint textId;
        public int userData;
        public int param;
        public DialogueParticipant participant; // null if the scene has none
    }

    public struct DialogueOption
    {
        public int index;        // pass to Choose
        public string text;      // empty for the default "continue"
        public string tag;
        public bool available;
        public bool isContinue;
        public int param;
        public int userData;
        public uint nodeId;
    }

    public enum DialogueStatus
    {
        Idle = 0, WaitingForChoice = 1, WaitingForTask = 2, Ended = 3,
    }

    public enum DialogueEndReason
    {
        None = 0, Completed = 1, Aborted = 2, NoEntry = 3, Loop = 4, AssetMissing = 5,
    }

    /// <summary>Implement on a component next to a runner to push world state into its variables.</summary>
    public interface IDialogueVariableSource
    {
        /// <summary>Called just before start, choose and refresh.</summary>
        void Refresh(DialogueRunner runner);
    }

    /// <summary>
    /// One conversation. The library stops whenever a line waits for a choice or a
    /// task has to run; this component turns that into events. Calls made from inside
    /// an event handler are queued and run after the current commands.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    [AddComponentMenu("AGES/Dialogue/Dialogue Runner")]
    [Icon("Packages/com.twest.ages.dialog/Editor/Icons/DialogueRunner.png")]
    [HelpURL("Packages/com.twest.ages.dialog/README.md")]
    public sealed class DialogueRunner : MonoBehaviour
    {
        const int MaxCallsPerPump = 1000; // stops tasks that finish at once from looping for ever

        [Tooltip("Dialogue asset this runner plays.")]
        public DialogueAsset asset;
        [Tooltip("Entry point used by Start Dialogue when none is given.")]
        public string entry = "start";
        [Tooltip("Start the entry point automatically when the scene starts.")]
        public bool startOnStart;
        [Tooltip("Drives random branch order.")]
        public int seed = 1;

        public event Action<DialogueLine> LineShown;
        public event Action<IReadOnlyList<DialogueOption>> ChoicesChanged;
        public event Action<DialogueEndReason> Ended;
        public event Action<uint> NodeEntered;

        ulong _instance; // survives a script reload, never saved
        ulong _instanceAsset;
        static ulong s_NextUser;

        readonly Queue<Action> _calls = new Queue<Action>();
        readonly Queue<AgesDialogCmd> _commands = new Queue<AgesDialogCmd>();
        readonly List<DialogueOption> _options = new List<DialogueOption>();
        readonly List<AgesDialogChoice> _choices = new List<AgesDialogChoice>();
        bool _pumping;
        uint _choiceSerial;

        // The node the library is waiting on: its action task, then its task effects,
        // then one complete.
        sealed class Job
        {
            public uint serial;
            public ulong assetId;
            public uint nodeId;
            public int param;
            public bool isAction; // only an action node accepts a result type
            public bool exec;
            public int execData;
            public readonly Queue<(int effect, int data)> effects = new Queue<(int, int)>();
            public AgesDialogResult result;
            public DialogueTaskContext running;
        }

        Job _job;

        public AgesDialogInstance Instance => new AgesDialogInstance { id = _instance };
        public IReadOnlyList<DialogueOption> Options => _options;
        public DialogueLine CurrentLine { get; private set; }

        public DialogueStatus Status =>
            DialogueWorld.TryGetInfo(Instance, out var info) ? (DialogueStatus)info.status : DialogueStatus.Idle;

        public bool IsRunning => Status == DialogueStatus.WaitingForChoice || Status == DialogueStatus.WaitingForTask;

        void Start()
        {
            if (startOnStart && asset != null) StartDialogue();
        }

        void OnDestroy() => Release();

        /// <summary>Destroys the instance; variables go back to their defaults next time.</summary>
        public void Release()
        {
            _calls.Clear();
            _commands.Clear();
            _options.Clear();
            _job = null;
            if (_instance != 0) DialogueWorld.Destroy(Instance);
            _instance = 0;
        }

        bool EnsureInstance()
        {
            if (asset == null) return false;
            if (_instance != 0 && _instanceAsset == asset.Id && DialogueWorld.TryGetInfo(Instance, out _))
            {
                DialogueWorld.Register(asset); // picks up edits
                return true;
            }
            Release();
            _instance = DialogueWorld.Create(asset, ++s_NextUser, unchecked((ulong)seed)).id;
            _instanceAsset = asset.Id;
            return true;
        }

        /// <summary>Starts at an entry point; variables keep their values. Refused while one is running.</summary>
        public bool StartDialogue(string entryName = null, string identifier = null)
        {
            if (!EnsureInstance() || IsRunning) return false;
            uint entryId = DialogueAsset.NameIdOrZero(string.IsNullOrEmpty(entryName) ? entry : entryName);
            uint identifierId = DialogueAsset.NameIdOrZero(identifier);
            Post(() =>
            {
                RefreshVariables();
                Check(DialogueWorld.Start(Instance, entryId, identifierId, _commands), "start");
            });
            return true;
        }

        public bool Choose(int index)
        {
            if (_options.Count == 0 && _instance != 0) Sync(); // the list is lost in a script reload
            if (index < 0 || index >= _options.Count || !_options[index].available) return false;
            uint serial = _choiceSerial; // the list the player saw
            Post(() =>
            {
                RefreshVariables();
                int r = DialogueWorld.Choose(Instance, serial, index, _commands);
                // The refresh may have taken the choice away: show the new list.
                if (r == AgesAbiH.AGES_ERR_STATE) ReadOptions(true);
                else Check(r, "choose");
            });
            return true;
        }

        public void Abort()
        {
            if (_instance == 0) return;
            Post(() =>
            {
                _job = null;
                Check(DialogueWorld.Abort(Instance, _commands), "abort");
            });
        }

        /// <summary>Re-evaluates the offered choices after variables changed.</summary>
        public void RefreshChoices()
        {
            if (_instance == 0) return;
            Post(() =>
            {
                RefreshVariables();
                Check(DialogueWorld.RefreshChoices(Instance, _commands), "refresh");
            });
        }

        /// <summary>Reads the current choices from the library, e.g. after a script reload or a state load.</summary>
        public void Sync()
        {
            if (!DialogueWorld.TryGetInfo(Instance, out var info)) return;
            _choiceSerial = info.serial;
            ReadOptions(true);
        }

        // ---- variables -----------------------------------------------------------

        bool Write(string variable, DialogueVariableType type, uint bits)
        {
            if (!EnsureInstance()) return false;
            int i = asset.VariableIndex(variable);
            if (i < 0 || asset.variables[i].type != type)
            {
                Debug.LogWarning($"[ages] {name}: '{asset.name}' has no {type} variable '{variable}'", this);
                return false;
            }
            DialogueWorld.WriteVariable(Instance, i, bits);
            return true;
        }

        public unsafe bool SetFloat(string variable, float value) =>
            Write(variable, DialogueVariableType.Float, *(uint*)&value);

        public bool SetInt(string variable, int value) =>
            Write(variable, DialogueVariableType.Int, unchecked((uint)value));

        public bool SetBool(string variable, bool value) =>
            Write(variable, DialogueVariableType.Bool, value ? 1u : 0u);

        bool Read(string variable, out uint bits)
        {
            bits = 0;
            return asset != null && DialogueWorld.TryReadVariable(Instance, asset.VariableIndex(variable), out bits);
        }

        public int GetInt(string variable) => Read(variable, out uint bits) ? unchecked((int)bits) : 0;
        public bool GetBool(string variable) => Read(variable, out uint bits) && bits != 0;
        public unsafe float GetFloat(string variable) => Read(variable, out uint bits) ? *(float*)&bits : 0f;

        void RefreshVariables()
        {
            foreach (var source in GetComponents<IDialogueVariableSource>()) source.Refresh(this);
        }

        // ---- pump ------------------------------------------------------------------

        void Check(int result, string what)
        {
            if (result < 0) Debug.LogWarning($"[ages] {name}: dialogue {what} failed: {AgesCore.ResultName(result)}", this);
        }

        void Post(Action call)
        {
            _calls.Enqueue(call);
            if (_pumping) return;
            _pumping = true;
            try
            {
                int budget = MaxCallsPerPump;
                while (_calls.Count > 0 && _instance != 0)
                {
                    if (budget-- == 0)
                    {
                        Debug.LogWarning($"[ages] {name}: the dialogue loops through tasks; aborted", this);
                        _calls.Clear();
                        _job = null;
                        DialogueWorld.Abort(Instance, _commands);
                        _commands.Clear();
                        break;
                    }
                    _calls.Dequeue()();
                    // A handler may destroy this runner: Release empties the queue.
                    while (_commands.Count > 0) Apply(_commands.Dequeue());
                    if (_job != null && _job.running == null) RunJob();
                }
            }
            finally { _pumping = false; }
        }

        void Apply(in AgesDialogCmd c)
        {
            switch (c.kind)
            {
                case AgesDialogH.AGES_DIALOG_CMD_NODE_ENTER:
                    NodeEntered?.Invoke(c.node_id);
                    break;
                case AgesDialogH.AGES_DIALOG_CMD_EXEC:
                    NewJob(c);
                    _job.isAction = true;
                    _job.exec = true;
                    _job.execData = unchecked((int)c.data);
                    break;
                case AgesDialogH.AGES_DIALOG_CMD_EFFECT:
                    NewJob(c);
                    _job.effects.Enqueue(((int)c.task_kind, unchecked((int)c.data)));
                    break;
                case AgesDialogH.AGES_DIALOG_CMD_LINE:
                    ShowLine(c);
                    break;
                case AgesDialogH.AGES_DIALOG_CMD_CHOICES:
                    _choiceSerial = c.serial;
                    ReadOptions(true);
                    break;
                case AgesDialogH.AGES_DIALOG_CMD_ENDED:
                    _job = null;
                    _options.Clear();
                    Ended?.Invoke((DialogueEndReason)c.end_reason);
                    break;
            }
        }

        void NewJob(in AgesDialogCmd c)
        {
            if (_job != null && _job.serial == c.serial) return;
            _job = new Job { serial = c.serial, assetId = c.asset_id, nodeId = c.node_id, param = (int)c.param };
            if (_options.Count == 0) return;
            _options.Clear();
            ChoicesChanged?.Invoke(_options); // nothing to pick while the task runs
        }

        void ShowLine(in AgesDialogCmd c)
        {
            var participant = DialogueParticipant.Find(c.speaker_id);
            var line = new DialogueLine
            {
                assetId = c.asset_id,
                nodeId = c.node_id,
                speaker = participant != null ? participant.DisplayName : DialogueWorld.NameOf(c.speaker_id),
                text = DialogueWorld.Text(c.text_id),
                textId = c.text_id,
                userData = unchecked((int)c.data),
                param = (int)c.param,
                participant = participant,
            };
            CurrentLine = line;
            if (participant != null) participant.Speak(this, line);
            LineShown?.Invoke(line);
        }

        void ReadOptions(bool notify)
        {
            DialogueWorld.ReadChoices(Instance, _choices);
            _options.Clear();
            for (int i = 0; i < _choices.Count; i++)
            {
                var c = _choices[i];
                _options.Add(new DialogueOption
                {
                    index = i,
                    text = DialogueWorld.Text(c.text_id),
                    tag = DialogueWorld.NameOf(c.tag_id),
                    available = c.available != 0,
                    isContinue = (c.flags & AgesDialogH.AGES_DIALOG_CHOICE_CONTINUE) != 0,
                    param = (int)c.param,
                    userData = unchecked((int)c.user_data),
                    nodeId = c.node_id,
                });
            }
            if (notify) ChoicesChanged?.Invoke(_options);
        }

        // ---- tasks -----------------------------------------------------------------

        void RunJob()
        {
            var job = _job;
            var node = (DialogueWorld.FindAsset(job.assetId) ?? asset)?.FindNode(job.nodeId);
            DialogueTask task = null;
            int data = 0;
            bool isAction = false;
            if (job.exec)
            {
                job.exec = false;
                isAction = true;
                task = node?.task;
                data = job.execData;
            }
            else if (job.effects.Count > 0)
            {
                var (effect, value) = job.effects.Dequeue();
                task = node != null && effect >= 0 && effect < node.effects.Count ? node.effects[effect].task : null;
                data = value;
            }
            else
            {
                _job = null;
                Finish(job);
                return;
            }

            var context = new DialogueTaskContext(this, DialogueWorld.FindAsset(job.assetId) ?? asset, job.nodeId, data,
                                                  job.param, (ctx, result) => TaskFinished(job, ctx, result, isAction));
            job.running = context;
            if (task == null)
            {
                context.Complete();
                return;
            }
            try { task.Execute(context); }
            catch (Exception e)
            {
                Debug.LogException(e, task);
                context.Abort();
            }
        }

        void Finish(Job job)
        {
            var result = job.result;
            uint serial = job.serial;
            // A node that only had task effects cannot be completed with Abort.
            bool abort = !job.isAction && result.type == AgesDialogH.AGES_DIALOG_RESULT_ABORT;
            _calls.Enqueue(() =>
            {
                int r = abort ? DialogueWorld.Abort(Instance, _commands)
                              : DialogueWorld.Complete(Instance, serial, result, _commands);
                if (r >= 0) return;
                Check(r, "complete");
                // For example AdvanceTo an unknown node: end rather than wait for ever.
                Check(DialogueWorld.Abort(Instance, _commands), "abort");
            });
        }

        void TaskFinished(Job job, DialogueTaskContext context, AgesDialogResult result, bool isAction)
        {
            if (_job != job || job.running != context) return; // aborted or restarted meanwhile
            if (result.type == AgesDialogH.AGES_DIALOG_RESULT_ABORT)
            {
                job.effects.Clear();
                job.result = result;
            }
            else if (isAction)
                job.result = result;
            // Continue from the pump, so tasks that finish at once do not recurse.
            Post(() => job.running = null);
        }
    }
}

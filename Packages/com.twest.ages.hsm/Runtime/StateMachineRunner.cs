// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Hsm
{
    /// <summary>One state machine instance for one agent.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    [AddComponentMenu("AGES/State Machines/State Machine Runner")]
    [Icon("Packages/com.twest.ages.hsm/Editor/Icons/StateMachineRunner.png")]
    public sealed class StateMachineRunner : MonoBehaviour
    {
        [Tooltip("Host that schedules and updates the state machines.")]
        public StateMachineHost host;
        [Tooltip("State machine this agent runs.")]
        public StateMachineAsset asset;

        ulong _id; // survives a script reload, never saved
        static ulong s_NextUser;

        public AgesHsmInstance Instance => new AgesHsmInstance { id = _id };
        public bool IsRunning => _id != 0;

        public void Register()
        {
            if (IsRunning || host == null || asset == null) return;
            _id = host.Scheduler.Create(asset, ++s_NextUser).id;
        }

        public void Unregister()
        {
            if (!IsRunning) return;
            if (host != null) host.Scheduler.Destroy(Instance);
            _id = 0;
        }

        public void SendEvent(string eventName, ulong payload = 0)
        {
            if (IsRunning) host.Scheduler.PostEvent(Instance, eventName, payload);
        }

        public void SetParameter(string parameter, float value)
        {
            int i = asset.ParameterIndex(parameter);
            if (!IsRunning || i < 0) return;
            if (asset.parameters[i].type == ParameterType.Int) host.Scheduler.SetInt(Instance, i, (int)value);
            else host.Scheduler.SetFloat(Instance, i, value);
        }

        public string ActivePath => IsRunning ? HsmSystem.Describe(Instance) : "(not running)";

        void Start()
        {
            if (!IsRunning) Register();
        }

        void OnDestroy() => Unregister();
    }
}

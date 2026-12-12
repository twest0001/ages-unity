// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Hsm
{
    /// <summary>Ticks one scheduler each frame for the runners that point at it.</summary>
    [AddComponentMenu("AGES/State Machines/State Machine Host")]
    [Icon("Packages/com.twest.ages.hsm/Editor/Icons/StateMachineHost.png")]
    public sealed class StateMachineHost : MonoBehaviour
    {
        HsmScheduler _scheduler;

        public HsmScheduler Scheduler => _scheduler ?? (_scheduler = new HsmScheduler());

        void Update() => _scheduler?.Tick(Time.deltaTime);

        void OnDisable()
        {
#if UNITY_EDITOR
            if (UnityEditor.EditorApplication.isCompiling)
            {
                _scheduler?.Dispose(); // native arrays only; instances live in the library
                _scheduler = null;
            }
#endif
        }

        void OnDestroy()
        {
            _scheduler?.Dispose();
            _scheduler = null;
        }
    }
}

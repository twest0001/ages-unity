// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>Base of the setup assets: raises <see cref="Edited"/> so live vehicles retune.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public abstract class VehicleSetupBase : ScriptableObject
    {
        public static event Action<VehicleSetupBase> Edited;

        /// <summary>Call after changing a value from code while vehicles are running.</summary>
        public void NotifyEdited() => Edited?.Invoke(this);

        protected virtual void OnValidate() => NotifyEdited();
    }
}

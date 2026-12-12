// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Burst;

namespace Ages.Vehicles
{
    /// <summary>What Burst jobs read to call ages_vehicle.</summary>
    public static class VehicleShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesVehicleApi>> Slot = SharedStatic<ApiSlot<AgesVehicleApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The vehicle system library. Vehicle setups and state are in the library's state
    /// blob, so a hot-swap needs nothing from the host: SystemHandle re-reads the table.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static class VehicleSystem
    {
        public const string Name = "vehicle";
        public const string Package = "com.twest.ages.vehicles";

        static SystemHandle<AgesVehicleApi> s_Handle;

        public static SystemHandle<AgesVehicleApi> Handle
        {
            get
            {
                if (s_Handle == null)
                    s_Handle = new SystemHandle<AgesVehicleApi>(Name, Package, AgesVehicleH.AGES_VEHICLE_API_MAJOR, VehicleShared.Slot);
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        public static SystemHandle<AgesVehicleApi> Open(string path = null)
        {
            AgesHost.EnsureInitialized();
            Handle.Open(path);
            return Handle;
        }
    }
}

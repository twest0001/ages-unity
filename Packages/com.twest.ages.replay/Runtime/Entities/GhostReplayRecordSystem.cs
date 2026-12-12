// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Entities;
using Unity.Netcode;
using Unity.Netcode.NetcodeTime;

namespace Ages.Replay.Entities
{
    /// <summary>Server side: records once per simulation tick, after the ghost systems.</summary>
    [WorldSystemFilter(WorldSystemFilterFlags.ServerSimulation)]
    [UpdateInGroup(typeof(GhostSimulationSystemGroup), OrderLast = true)]
    public partial struct GhostReplayRecordSystem : ISystem
    {
        public void OnCreate(ref SystemState state) => state.RequireForUpdate<NetworkTime>();

        public void OnUpdate(ref SystemState state)
        {
            var time = SystemAPI.GetSingleton<NetworkTime>();
            if (!time.ServerTick.IsValid) return;
            // A re-simulated prediction tick was already recorded.
            if (time.IsInPredictionLoop && !time.IsFirstTimeFullyPredictingTick) return;
            uint tick = time.ServerTick.TickIndexForValidTick;
            int rate = SystemAPI.TryGetSingleton<ClientServerTickRate>(out var r) && r.SimulationTickRate > 0 ? r.SimulationTickRate : 60;
            GhostReplaySource.Pump(state.World, GhostReplayWorld.Server, tick, tick / (double)rate);
        }
    }

    /// <summary>Client side: records what is presented, once per frame.</summary>
    [WorldSystemFilter(WorldSystemFilterFlags.ClientSimulation)]
    [UpdateInGroup(typeof(PresentationSystemGroup))]
    public partial struct GhostReplayClientRecordSystem : ISystem
    {
        public void OnCreate(ref SystemState state) => state.RequireForUpdate<NetworkTime>();

        public void OnUpdate(ref SystemState state)
        {
            var time = SystemAPI.GetSingleton<NetworkTime>();
            if (!time.ServerTick.IsValid) return;
            GhostReplaySource.Pump(state.World, GhostReplayWorld.Client, time.ServerTick.TickIndexForValidTick,
                                   SystemAPI.Time.ElapsedTime);
        }
    }
}

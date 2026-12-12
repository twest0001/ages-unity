// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if AGES_MOVE_NETCODE
using System;
using Ages.Move.Netcode;
using Ages.Netcode;
using UnityEngine;

namespace Ages.Move
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static partial class Tests
    {
        public static void ValidateNetLoopback() => Run(NetLoopback);

        const int LossFrom = 400, MispredictAt = 600, DriveUntil = 800, Frames = 900;
        const float Aside = 0.07f; // past the 5 cm reconcile tolerance

        // One server and two clients over a 150 ms loopback with jitter, then loss,
        // then (loss off, so it is measured alone) a server-only shove the clients
        // cannot predict. Smoothing halves a correction every 0.1 s, so the 1 cm
        // per tick limit holds for corrections up to about 7.7 cm.
        static void NetLoopback()
        {
            using (var stage = new Stage())
            {
                var net = new LoopbackNet(7) { RoundTripMs = 150, JitterMs = 20 };
                var worlds = new[] { stage.World, ClientWorld("Client 1"), ClientWorld("Client 2") };
                var syncs = new AgesMoveNetSync[3];
                var motors = new AgesCharacterMotor[3, 2];
                try
                {
                    for (int w = 0; w < 3; w++)
                    {
                        syncs[w] = new AgesMoveNetSync(worlds[w], net.Link((ulong)w), w == 0);
                        for (int c = 0; c < 2; c++)
                        {
                            var motor = stage.Motor(new Vector3(c * 6f - 3f, 0, 0));
                            stage.World.Remove(motor);
                            motor.visual = new GameObject("Visual").transform;
                            motor.visual.SetParent(motor.transform, false);
                            motor.visual.localPosition = new Vector3(0, Stage.Height * 0.5f, 0);
                            motor.world = null;
                            worlds[w].Add(motor);
                            syncs[w].Register((ulong)c + 1, motor, (ulong)c + 1);
                            motors[w, c] = motor;
                        }
                    }

                    int lossless = 0, first = 0, last = 0;
                    float step = 0, lossStep = 0;
                    Vector3 shownBefore = default;
                    var mine = motors[1, 0];
                    for (int frame = 0; frame < Frames; frame++)
                    {
                        if (frame == LossFrom)
                        {
                            lossless = syncs[1].Corrections + syncs[2].Corrections;
                            net.LossPermille = 50;
                        }
                        if (frame == MispredictAt)
                        {
                            net.LossPermille = 0;
                            var server = motors[0, 0];
                            server.Teleport(server.transform.position + Vector3.forward * Aside);
                        }
                        Press(motors[1, 0], motors[2, 1], frame);
                        net.Update(frame * 20L);
                        int before = syncs[1].Corrections;
                        foreach (var world in worlds) world.Step();
                        if (frame >= MispredictAt && syncs[1].Corrections > before)
                        {
                            if (first == 0) first = frame;
                            if (frame < MispredictAt + 120) last = frame;
                        }
                        worlds[1].Present(1f, 0.02f);
                        Vector3 shown = mine.visual.position;
                        if (frame >= LossFrom)
                        {
                            float beyond = (shown - shownBefore - (mine.State.position.ToUnity() - Previous(worlds[1], mine))).magnitude;
                            if (frame < MispredictAt) lossStep = Mathf.Max(lossStep, beyond);
                            else step = Mathf.Max(step, beyond);
                        }
                        shownBefore = shown;
                    }

                    Check(lossless == 0, "move.net.lossless", $"{lossless} corrections in {LossFrom} ticks without loss");
                    Check(first > 0 && last - MispredictAt <= 30, "move.net.converge",
                        $"corrected {first - MispredictAt} ticks after the shove, last correction {last - MispredictAt} ticks after it");
                    Check(step < 0.01f, "move.net.smooth",
                        $"after the forced mispredict, largest visual step beyond motion {step * 100:F3} cm/frame " +
                        $"(during packet loss {lossStep * 100:F3})");
                    float a = (motors[0, 0].Position - motors[1, 0].Position).magnitude;
                    float b = (motors[0, 1].Position - motors[2, 1].Position).magnitude;
                    float proxy = (motors[0, 0].Position - motors[2, 0].Position).magnitude;
                    Check(a < 0.05f && b < 0.05f && proxy < 0.05f, "move.net.agree",
                        $"at rest, client vs server {a * 100:F2} and {b * 100:F2} cm, proxy {proxy * 100:F2} cm");
                    Debug.Log($"[move net] corrections {syncs[1].Corrections} + {syncs[2].Corrections}, resimulated ticks " +
                              $"{syncs[1].ResimulatedTicks} + {syncs[2].ResimulatedTicks}, rejected {syncs[0].Rejected}, " +
                              $"server sent {syncs[0].BytesSent / (Frames * 0.02f) / 1024f:F1} KiB/s");
                }
                finally
                {
                    foreach (var sync in syncs) sync?.Dispose();
                    worlds[1].Release();
                    worlds[2].Release();
                }
            }
        }

        static AgesMotionWorld ClientWorld(string name)
        {
            var world = new GameObject(name).AddComponent<AgesMotionWorld>();
            world.automatic = false;
            world.tickSeconds = 0.02f;
            world.Create();
            return world;
        }

        // Client 1 walks back and forth; client 2 walks a square, jumps and crouches.
        static void Press(AgesCharacterMotor one, AgesCharacterMotor two, int frame)
        {
            bool driving = frame < DriveUntil;
            one.MoveVelocity(driving ? Vector3.right * ((frame / 75) % 2 == 0 ? 3f : -3f) : Vector3.zero);
            var sides = new[] { Vector3.forward, Vector3.right, Vector3.back, Vector3.left };
            two.MoveVelocity(driving ? sides[(frame / 50) % 4] * 3f : Vector3.zero);
            if (driving && frame % 140 == 60) two.Jump();
            two.Crouch(driving && frame % 330 >= 260);
        }

        static Vector3 Previous(AgesMotionWorld world, AgesCharacterMotor motor)
        {
            if (!motor.TryGetState(world.Tick - 2, out var state)) throw new InvalidOperationException("no history");
            return state.position.ToUnity();
        }
    }
}
#endif

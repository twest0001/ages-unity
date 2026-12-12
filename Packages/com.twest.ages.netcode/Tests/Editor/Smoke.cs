// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// -executeMethod Ages.Netcode.Tests.Smoke.Run prints AGES-PASS or AGES-FAIL.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Netcode.Tests
{
    public static class Smoke
    {
        public static void Run()
        {
            try
            {
                Loopback();
                History();
                Keys();
                Debug.Log("AGES-PASS netcode base");
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL netcode base " + e.Message);
                UnityEditor.EditorApplication.Exit(1);
            }
        }

        static void Check(bool condition, string what)
        {
            if (!condition) throw new Exception(what);
        }

        static List<int> Exchange(ulong seed, out long retransmits)
        {
            var net = new LoopbackNet(seed) { RoundTripMs = 100, JitterMs = 40, LossPermille = 100 };
            var server = net.Link(0);
            var client = net.Link(1);
            var got = new List<int>();
            server.Received += (from, channel, data) =>
            {
                Check(from == 1 && channel == NetChannel.Messages, "sender");
                got.Add(BitConverter.ToInt32(data.Array, data.Offset));
            };
            for (int i = 0; i < 200; i++)
            {
                client.Send(0, NetChannel.Messages, BitConverter.GetBytes(i), 4);
                net.Update(i * 33);
            }
            net.Update(1000000);
            Check(net.Idle, "undelivered");
            retransmits = net.Retransmits;
            return got;
        }

        static void Loopback()
        {
            var a = Exchange(7, out long lost);
            Check(a.Count == 200 && lost > 0, "loss is retransmitted");
            for (int i = 0; i < a.Count; i++) Check(a[i] == i, "messages stay in order");
            Exchange(7, out long again);
            Check(again == lost, "deterministic");
        }

        static void History()
        {
            var h = new RollbackHistory<int>(4);
            for (uint t = 1; t <= 6; t++) h.Record(t, (int)t * 10);
            Check(h.Count == 4 && h.TickAt(0) == 3, "oldest dropped");
            Check(h.TryGet(4, out int v) && v == 40, "lookup");
            h.ForgetThrough(4);
            Check(h.Count == 2 && h[0] == 50 && h[1] == 60, "replay set");
            var clock = new TickClock(0.1);
            Check(clock.Advance(0.25) == 2 && clock.Advance(0.06) == 1 && clock.Tick == 3, "ticks");
            Check(clock.Advance(100, 5) == 5, "stall");
        }

        static void Keys()
        {
            short generator = short.MaxValue;
            Check(PredictionKey.Next(ref generator).Current == short.MaxValue, "last key");
            Check(PredictionKey.Next(ref generator).Current == 1, "wrap");
            Check(System.Runtime.InteropServices.Marshal.SizeOf<PredictionKey>() == 8, "layout");
            var ring = new PredictionAckRing();
            ring.Put(new PredictionKey { Current = 5 });
            ring.Put(new PredictionKey { Current = 37 });
            Check(ring.Has(37) && !ring.Has(5), "ring slot");
        }
    }
}

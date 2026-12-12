// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Netcode.Components;
using UnityEditor;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Move.Netcode.EditorTools
{
    [CustomEditor(typeof(AgesMotorNetwork))]
    [CanEditMultipleObjects]
    sealed class MotorNetworkEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var label = new Label("The server owns the truth, the owner predicts, others interpolate. Drive the motor on its owner.");
            label.AddToClassList("ages-muted");
            label.AddToClassList("ages-wrap-text");
            body.Add(label);
            if (!EditorApplication.isPlaying) return;
            var live = new StatsPanel();
            body.Add(live);
            body.schedule.Execute(() =>
            {
                var n = target as AgesMotorNetwork;
                if (n == null) return;
                live.Set("Role", n.IsSpawned ? n.Motor.Role.ToString() : "not spawned");
            }).Every(200);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var n = (AgesMotorNetwork)target;
            var transform = n.GetComponent<NetworkTransform>();
            if (transform != null)
                yield return AgesIssue.Error("NetworkTransform fights prediction.", transform).WithFix("Remove NetworkTransform",
                    () => Undo.DestroyObjectImmediate(transform));
        }
    }

    [CustomEditor(typeof(AgesMoveNetHost))]
    sealed class MoveNetHostEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var live = new StatsPanel();
            body.Add(live);
            body.schedule.Execute(() =>
            {
                var sync = (target as AgesMoveNetHost)?.Sync;
                if (sync == null)
                {
                    live.Set("State", "waiting for a networked character", AgesStatus.Off);
                    return;
                }
                live.Set("State", sync.IsServer ? "server" : "client", AgesStatus.Ok);
                live.Set("Corrections", sync.Corrections.ToString());
                live.Set("Ticks simulated again", sync.ResimulatedTicks.ToString());
                live.Set("Refused packets", sync.Rejected.ToString());
                live.Set("Sent", $"{sync.BytesSent / 1024f:F1} KiB");
            }).Every(250);
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sockets;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>The socket types the kit places, and the item tags that fit them.</summary>
    public static class HouseSockets
    {
        /// <summary>A window: a board goes over it.</summary>
        public const string WindowBoard = "window.board";
        /// <summary>A corner of a roof plane: a tarp is tied here.</summary>
        public const string RoofTarp = "roof.tarp";
        /// <summary>A spot in front of a door where a sandbag goes.</summary>
        public const string DoorSandbag = "door.sandbag";
        /// <summary>A point to strap something down to the ground or the roof.</summary>
        public const string TieDown = "tiedown";
        /// <summary>A low spot in a yard where a pump drains water.</summary>
        public const string PumpDrain = "pump.drain";
        /// <summary>Where a transformer sits on a power pole.</summary>
        public const string Transformer = "transformer";

        /// <summary>All six types.</summary>
        public static readonly string[] All = { WindowBoard, RoofTarp, DoorSandbag, TieDown, PumpDrain, Transformer };

        /// <summary>Tells the socket system about the kit's types (colors for gizmos and the inspector's type list).</summary>
        public static void Register()
        {
            InteractionSockets.RegisterType(WindowBoard, new Color(0.95f, 0.65f, 0.2f));
            InteractionSockets.RegisterType(RoofTarp, new Color(0.3f, 0.7f, 1f));
            InteractionSockets.RegisterType(DoorSandbag, new Color(0.85f, 0.8f, 0.4f));
            InteractionSockets.RegisterType(TieDown, new Color(0.9f, 0.3f, 0.3f));
            InteractionSockets.RegisterType(PumpDrain, new Color(0.3f, 0.5f, 1f));
            InteractionSockets.RegisterType(Transformer, new Color(0.7f, 0.4f, 0.9f));
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void RegisterAtStart() => Register();

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
        static void RegisterInEditor() => Register();
#endif

        /// <summary>Adds a socket under the parent. The socket faces along <paramref name="outward"/> and lies on the surface.</summary>
        public static InteractionSocket Add(Transform parent, string name, string type, Vector3 localPosition, Vector3 outward, Vector2 size, string itemTag)
        {
            var go = new GameObject(name);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = localPosition;
            var up = Mathf.Abs(Vector3.Dot(outward.normalized, Vector3.up)) > 0.95f ? Vector3.forward : Vector3.up;
            go.transform.localRotation = Quaternion.LookRotation(outward.normalized, up);
            var socket = go.AddComponent<InteractionSocket>();
            socket.socketType = type;
            socket.size = size;
            if (!string.IsNullOrEmpty(itemTag)) socket.acceptedItemTags.Add(itemTag);
            return socket;
        }
    }
}

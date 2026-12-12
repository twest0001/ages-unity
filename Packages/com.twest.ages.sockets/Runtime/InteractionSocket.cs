// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Sockets
{
    /// <summary>
    /// A named attach point on an object: a spot where an item (a board, a tarp, a sandbag, a rope) can be placed.
    /// The socket's forward axis (blue arrow) points out of the surface it sits on. Items find sockets through
    /// <see cref="InteractionSockets"/> and claim one with <see cref="TryAttach"/>.
    /// </summary>
    [AddComponentMenu("AGES/Interaction Sockets/Interaction Socket")]
    [DisallowMultipleComponent]
    [ExecuteAlways]
    [HelpURL("Packages/com.twest.ages.sockets/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.sockets/Editor/Icons/InteractionSocket.png")]
    public sealed class InteractionSocket : MonoBehaviour
    {
        [Tooltip("What kind of attach point this is, for example window.board or tiedown. Items ask for a type.")]
        public string socketType = "generic";

        [Tooltip("Size of the spot in meters (width, height), for gizmos and for items that need room.")]
        public Vector2 size = new Vector2(0.5f, 0.5f);

        [Min(1), Tooltip("How many items can use this socket at once.")]
        public int capacity = 1;

        [Tooltip("Only items carrying one of these tags can attach. Empty: any item.")]
        public List<string> acceptedItemTags = new List<string>();

        [Tooltip("Items snap to the socket's position and rotation when they attach.")]
        public bool snapItems = true;

        [Tooltip("Label shown in the scene and the socket browser. Empty: the object's name.")]
        public string displayName;

        readonly List<GameObject> _occupants = new List<GameObject>();

        /// <summary>Items attached right now.</summary>
        public IReadOnlyList<GameObject> Occupants => _occupants;

        /// <summary>True while there is room for another item.</summary>
        public bool HasRoom
        {
            get { Prune(); return _occupants.Count < Mathf.Max(1, capacity); }
        }

        /// <summary>The label to show.</summary>
        public string Label => string.IsNullOrEmpty(displayName) ? name : displayName;

        /// <summary>Outward direction of the surface.</summary>
        public Vector3 Normal => transform.forward;

        /// <summary>Raised when an item attaches.</summary>
        public event Action<InteractionSocket, GameObject> Attached;
        /// <summary>Raised when an item leaves.</summary>
        public event Action<InteractionSocket, GameObject> Detached;

        void OnEnable() => InteractionSockets.Register(this);
        void OnDisable() => InteractionSockets.Unregister(this);

        void Prune() => _occupants.RemoveAll(o => o == null);

        /// <summary>True when an item with this tag (null: untagged) may attach, ignoring free room.</summary>
        public bool Accepts(string itemTag)
        {
            if (acceptedItemTags == null || acceptedItemTags.Count == 0) return true;
            return itemTag != null && acceptedItemTags.Contains(itemTag);
        }

        /// <summary>Attaches an item. Returns false when full or when the item's tag is not accepted.</summary>
        public bool TryAttach(GameObject item, string itemTag = null)
        {
            if (item == null || !Accepts(itemTag) || !HasRoom || _occupants.Contains(item)) return false;
            _occupants.Add(item);
            if (snapItems) item.transform.SetPositionAndRotation(transform.position, transform.rotation);
            Attached?.Invoke(this, item);
            return true;
        }

        /// <summary>Frees the item's spot. Returns false when it was not attached here.</summary>
        public bool Detach(GameObject item)
        {
            if (item == null || !_occupants.Remove(item)) return false;
            Detached?.Invoke(this, item);
            return true;
        }

        /// <summary>Frees every spot.</summary>
        public void Clear()
        {
            var copy = _occupants.ToArray();
            _occupants.Clear();
            foreach (var o in copy) if (o != null) Detached?.Invoke(this, o);
        }

#if UNITY_EDITOR
        void OnDrawGizmos() => Draw(false);
        void OnDrawGizmosSelected() => Draw(true);

        void Draw(bool selected)
        {
            var color = InteractionSockets.ColorOf(socketType);
            if (!selected) color.a = 0.55f;
            Gizmos.color = color;
            var old = Gizmos.matrix;
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.DrawWireCube(Vector3.zero, new Vector3(size.x, size.y, 0.02f));
            Gizmos.DrawLine(Vector3.zero, Vector3.forward * Mathf.Max(0.25f, size.y * 0.6f));
            Gizmos.matrix = old;
            if (selected) UnityEditor.Handles.Label(transform.position + Vector3.up * 0.2f, Label + "  (" + socketType + ")");
        }
#endif
    }
}

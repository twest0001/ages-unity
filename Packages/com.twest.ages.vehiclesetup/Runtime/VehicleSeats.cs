// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.VehicleSetup
{
    /// <summary>A seat (or a standing place such as a basket) with its exit points.</summary>
    [Serializable]
    public sealed class VehicleSeat
    {
        public string label = "Driver";
        [Tooltip("Where the occupant sits or stands.")] public Transform seat;
        [Tooltip("Where the occupant steps out, tried in order; the first free one is used.")] public List<Transform> exits = new List<Transform>();
        [Tooltip("This seat drives the vehicle.")] public bool driver;
        [Tooltip("This seat works the boom (a basket or a platform).")] public bool controlsBoom;
        [Tooltip("The occupant stands upright instead of sitting: it keeps its own pose and only follows the seat.")] public bool standing;
        [NonSerialized] public GameObject occupant;
        [NonSerialized] public VehicleOccupantState saved;
    }

    /// <summary>What an occupant was before it got in, so exiting puts it back.</summary>
    public sealed class VehicleOccupantState
    {
        public Transform parent;
        public bool wasKinematic, hadBody;
        public readonly List<Behaviour> disabledBehaviours = new List<Behaviour>();
        public readonly List<Collider> disabledColliders = new List<Collider>();
    }

    /// <summary>
    /// Seats of a vehicle: who sits where, entering and leaving. The occupant is carried by the seat; its controller,
    /// colliders and body are switched off while seated, and the first free exit point that has room takes it back.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Vehicle Setup/Vehicle Seats")]
    [Icon("Packages/com.twest.ages.vehiclesetup/Editor/Icons/AgesVehiclesetupComponent.png")]
    [HelpURL("https://github.com/twest/AGES/blob/main/Packages/com.twest.ages.vehiclesetup/Documentation~/index.md")]
    public sealed class VehicleSeats : MonoBehaviour
    {
        public List<VehicleSeat> seats = new List<VehicleSeat>();
        [Min(0), Tooltip("A character this close to a seat can get in.")] public float enterRange = 2.5f;
        [Tooltip("Layers that block an exit point.")] public LayerMask blockers = ~0;
        [Min(0.1f), Tooltip("Radius of the check for room at an exit point.")] public float exitRadius = 0.35f;
        [Min(0.5f), Tooltip("Height of the check for room at an exit point.")] public float exitHeight = 1.8f;
        [Tooltip("The vehicle controller to hand over to the driver. Empty: found on this object.")] public VehicleController controller;

        public UnityEvent<GameObject, int> onEnter = new UnityEvent<GameObject, int>();
        public UnityEvent<GameObject, int> onExit = new UnityEvent<GameObject, int>();

        public int Count => seats.Count;
        public bool IsOccupied(int index) => index >= 0 && index < seats.Count && seats[index].occupant != null;
        public GameObject Driver { get { foreach (var s in seats) if (s.driver && s.occupant != null) return s.occupant; return null; } }
        public int SeatOf(GameObject occupant) { for (int i = 0; i < seats.Count; i++) if (seats[i].occupant == occupant) return i; return -1; }

        /// <summary>The nearest free seat to a position within <see cref="enterRange"/>, or -1.</summary>
        public int NearestFreeSeat(Vector3 position)
        {
            int best = -1;
            float bestD = enterRange;
            for (int i = 0; i < seats.Count; i++)
            {
                var s = seats[i];
                if (s.seat == null || s.occupant != null) continue;
                float d = Vector3.Distance(s.seat.position, position);
                // a seat is also reachable from its exit points
                foreach (var e in s.exits) if (e != null) d = Mathf.Min(d, Vector3.Distance(e.position, position));
                if (d <= bestD) { bestD = d; best = i; }
            }
            return best;
        }

        /// <summary>Gets <paramref name="who"/> into the nearest free seat in range (or seat <paramref name="seatIndex"/>). False when there is none.</summary>
        public bool TryEnter(GameObject who, int seatIndex = -1)
        {
            if (who == null || SeatOf(who) >= 0) return false;
            int index = seatIndex >= 0 ? seatIndex : NearestFreeSeat(who.transform.position);
            if (index < 0 || index >= seats.Count || seats[index].occupant != null || seats[index].seat == null) return false;
            var s = seats[index];
            var state = new VehicleOccupantState { parent = who.transform.parent };
            foreach (var c in who.GetComponentsInChildren<Collider>())
            {
                if (c.enabled && !c.isTrigger && !c.transform.IsChildOf(transform)) { c.enabled = false; state.disabledColliders.Add(c); }
            }
            var rb = who.GetComponent<Rigidbody>();
            if (rb != null) { state.hadBody = true; state.wasKinematic = rb.isKinematic; rb.isKinematic = true; }
            who.transform.SetParent(s.seat, false);
            who.transform.localPosition = Vector3.zero;
            who.transform.localRotation = Quaternion.identity;
            s.occupant = who;
            s.saved = state;
            if (s.driver) { if (controller == null) controller = GetComponent<VehicleController>(); }
            onEnter.Invoke(who, index);
            return true;
        }

        /// <summary>Gets an occupant out at the first exit point with room. False when every exit is blocked.</summary>
        public bool TryExit(GameObject who)
        {
            int index = SeatOf(who);
            if (index < 0) return false;
            var s = seats[index];
            Transform exit = null;
            foreach (var e in s.exits)
                if (e != null && HasRoom(e.position)) { exit = e; break; }
            if (exit == null && s.exits.Count == 0 && s.seat != null && HasRoom(s.seat.position + Vector3.up * 0.1f)) exit = s.seat;
            if (exit == null) return false;
            Release(s, who, exit.position, Quaternion.Euler(0f, exit.eulerAngles.y, 0f));
            onExit.Invoke(who, index);
            return true;
        }

        /// <summary>Throws everyone out where they sit (a crash, a vehicle that is destroyed).</summary>
        public void EjectAll()
        {
            for (int i = 0; i < seats.Count; i++)
            {
                var s = seats[i];
                if (s.occupant == null) continue;
                var who = s.occupant;
                Release(s, who, s.seat.position + transform.right * 0.8f, Quaternion.Euler(0f, transform.eulerAngles.y, 0f));
                onExit.Invoke(who, i);
            }
        }

        void Release(VehicleSeat s, GameObject who, Vector3 position, Quaternion rotation)
        {
            var state = s.saved;
            who.transform.SetParent(state?.parent, true);
            who.transform.SetPositionAndRotation(position, rotation);
            if (state != null)
            {
                foreach (var b in state.disabledBehaviours) if (b != null) b.enabled = true;
                foreach (var c in state.disabledColliders) if (c != null) c.enabled = true;
                var rb = who.GetComponent<Rigidbody>();
                if (rb != null && state.hadBody) { rb.isKinematic = state.wasKinematic; if (!rb.isKinematic) { rb.linearVelocity = Vector3.zero; rb.angularVelocity = Vector3.zero; } }
            }
            s.occupant = null;
            s.saved = null;
        }

        /// <summary>True when a standing character fits at a point.</summary>
        public bool HasRoom(Vector3 position)
        {
            Vector3 a = position + Vector3.up * exitRadius, b = position + Vector3.up * (exitHeight - exitRadius);
            var hits = Physics.OverlapCapsule(a, b, exitRadius, blockers, QueryTriggerInteraction.Ignore);
            foreach (var h in hits)
                if (!h.transform.IsChildOf(transform)) return false;
            // and ground below
            return Physics.Raycast(position + Vector3.up * 0.5f, Vector3.down, 2f, blockers, QueryTriggerInteraction.Ignore);
        }

        void OnDrawGizmosSelected()
        {
            foreach (var s in seats)
            {
                if (s == null || s.seat == null) continue;
                Gizmos.color = s.driver ? new Color(0.2f, 0.9f, 0.4f) : new Color(0.3f, 0.7f, 1f);
                Gizmos.DrawWireCube(s.seat.position + Vector3.up * 0.3f, new Vector3(0.45f, 0.6f, 0.45f));
                Gizmos.color = new Color(1f, 1f, 0.3f);
                foreach (var e in s.exits) if (e != null) { Gizmos.DrawWireSphere(e.position, 0.15f); Gizmos.DrawLine(s.seat.position, e.position); }
            }
        }
    }
}

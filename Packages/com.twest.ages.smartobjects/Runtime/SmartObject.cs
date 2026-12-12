// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.SmartObjects
{
    /// <summary>A GameObject that advertises its template's slots. Moves are batched by the world.</summary>
    [AddComponentMenu("AGES/Smart Objects/Smart Object")]
    [Icon("Packages/com.twest.ages.smartobjects/Editor/Icons/SmartObject.png")]
    public sealed class SmartObject : MonoBehaviour
    {
        [Tooltip("Smart object world this object registers with.")]
        public SmartObjectWorld world;
        [Tooltip("Template that defines the slots this object advertises.")]
        public SmartObjectTemplate template;
        [Tooltip("Tags that describe this object, which users can filter slots by.")]
        public string[] tags;

        ulong _id; // survives a script reload, never saved

        public bool IsRegistered => _id != 0;
        public AgesSobjObject Handle => new AgesSobjObject { id = _id };

        public void Register(ulong user = 0)
        {
            if (IsRegistered || world == null || template == null) return;
            world.Create();
            Sobj.RegisterTemplate(template.ToData());
            _id = world.CreateObject(template.Id, transform.position, transform.rotation, Sobj.TagIds(tags), user).id;
            transform.hasChanged = false;
            world.Track(this);
        }

        public void Unregister()
        {
            if (!IsRegistered) return;
            if (world != null)
            {
                world.Untrack(this);
                if (world.IsCreated && Sobj.Handle.IsAttached) world.DestroyObject(Handle);
            }
            _id = 0;
        }

        void OnEnable()
        {
            if (!Application.isPlaying) return;
            if (!IsRegistered) Register();
            else if (world != null && world.IsCreated) world.SetObjectEnabled(Handle, true);
        }

        void Start()
        {
            if (!IsRegistered) Register(); // the world may have been assigned after OnEnable
        }

        void OnDisable()
        {
#if UNITY_EDITOR
            // A script reload disables everything; the claims must survive it.
            if (UnityEditor.EditorApplication.isCompiling) return;
#endif
            if (Application.isPlaying && IsRegistered && world != null && world.IsCreated && gameObject.scene.isLoaded)
                world.SetObjectEnabled(Handle, false);
        }

        void OnDestroy() => Unregister();

        void OnDrawGizmosSelected()
        {
            if (template == null) return;
            foreach (var slot in template.slots)
            {
                Vector3 p = transform.TransformPoint(slot.position);
                Quaternion r = transform.rotation * Quaternion.Euler(slot.rotation);
                Gizmos.color = Color.cyan;
                Gizmos.DrawWireSphere(p, 0.25f);
                Gizmos.color = Color.blue;
                Gizmos.DrawLine(p, p + r * Vector3.forward * 0.6f);
            }
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>One value of a host context: a location, with an optional rotation and entity.</summary>
    public struct AgesContextValue
    {
        public Vector3 position;
        public Quaternion rotation;
        public bool hasRotation;
        public ulong entity;

        public static AgesContextValue At(Vector3 position) => new AgesContextValue { position = position, rotation = Quaternion.identity };

        public static AgesContextValue From(Transform t)
        {
            var e = t.GetComponent<AgesQueryEntity>();
            return new AgesContextValue { position = t.position, rotation = t.rotation, hasRotation = true, entity = e != null ? e.Id : 0 };
        }
    }

    /// <summary>
    /// A named set of locations that generators and tests read ("Threat",
    /// "Home"). A run request can supply the values itself; otherwise Provide is
    /// asked. The default provider returns every object with the Unity tag below;
    /// subclass it for anything else. Values are read once, when the query starts.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Environment Queries/Query Context", fileName = "QueryContext")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/EnvQuery.png")]
    public class AgesQueryContext : ScriptableObject
    {
        [Tooltip("Objects with this Unity tag are the context's values. Empty: the run request supplies them.")]
        public string objectTag;

        /// <summary>The context id in templates and runs. Ids below 16 are reserved.</summary>
        public uint Id
        {
            get
            {
                uint id = AgesCore.NameId(name);
                return id < 16 ? id + 16 : id;
            }
        }

        public virtual void Provide(Component querier, List<AgesContextValue> into)
        {
            if (string.IsNullOrEmpty(objectTag)) return;
            foreach (var go in GameObject.FindGameObjectsWithTag(objectTag))
                into.Add(AgesContextValue.From(go.transform));
        }
    }
}

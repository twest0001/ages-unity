// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Sky.Components
{
    /// <summary>Enabled instances of a sky component type, in the order they were enabled.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class SkyRegistry<T> where T : MonoBehaviour
    {
        static readonly List<T> s_All = new List<T>();
        public static IReadOnlyList<T> All => s_All;

        public static T First
        {
            get
            {
                for (int i = 0; i < s_All.Count; i++)
                    if (s_All[i] != null) return s_All[i];
                return null;
            }
        }

        internal static void Add(T item)
        {
            s_All.Remove(item);
            s_All.Add(item);
        }

        internal static void Remove(T item) => s_All.Remove(item);
    }

    /// <summary>
    /// Base of the sky components. Values start from the native library's defaults
    /// (never from numbers written here) and a version counter tells the environment
    /// when to send them again.
    /// </summary>
    public abstract class SkyBehaviour : MonoBehaviour
    {
        [SerializeField, HideInInspector] bool _initialised;
        int _version = 1;

        /// <summary>Changes whenever the component's settings may have changed.</summary>
        public int Version => _version;

        /// <summary>Call after changing settings from a script.</summary>
        public void MarkDirty() => _version++;

        /// <summary>Fills the settings from the library if that has not happened yet.</summary>
        public bool EnsureDefaults()
        {
            if (_initialised) return true;
            if (!LoadDefaults()) return false;
            _initialised = true;
            MarkDirty();
            return true;
        }

        /// <summary>Replaces the settings with the library's defaults.</summary>
        public void ResetToDefaults()
        {
            _initialised = false;
            EnsureDefaults();
        }

        /// <summary>Settings were filled by someone else (a preset): do not overwrite them.</summary>
        public void MarkInitialised()
        {
            _initialised = true;
            MarkDirty();
        }

        protected abstract bool LoadDefaults();

        protected virtual void Reset() => ResetToDefaults();
        protected virtual void OnValidate() => MarkDirty();
        void OnDidApplyAnimationProperties() => MarkDirty();
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Move
{
    /// <summary>A curve layered moves can use, baked to evenly spaced samples.</summary>
    [Serializable]
    public sealed class AgesSetCurve
    {
        [Tooltip("Layered move presets refer to the curve by this name.")]
        public string name = "curve";
        [Tooltip("Three curves (x, y, z) instead of one.")]
        public bool vector;
        [Tooltip("Curve for the X axis over the move's normalized time.")]
        public AnimationCurve x = AnimationCurve.Linear(0, 0, 1, 1);
        [Tooltip("Curve for the Y axis over the move's normalized time.")]
        public AnimationCurve y = AnimationCurve.Linear(0, 0, 1, 0);
        [Tooltip("Curve for the Z axis over the move's normalized time.")]
        public AnimationCurve z = AnimationCurve.Linear(0, 0, 1, 0);
        [Tooltip("Number of evenly spaced samples the curve is baked to; more is smoother but larger.")]
        [Range(2, 256)] public int samples = 32;
    }

    /// <summary>
    /// A character type's movement: its modes and their settings, the shared and
    /// crouch settings, and curves. The library cooks it into a versioned blob.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Movement/Movement Set", fileName = "MovementSet")]
    [Icon("Packages/com.twest.ages.move/Editor/Icons/MovementSet.png")]
    [HelpURL("Packages/com.twest.ages.move/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class AgesMovementSet : ScriptableObject
    {
        [Tooltip("The mode a character starts in.")]
        public string defaultMode = "walking";
        [Tooltip("Settings shared by every mode, such as speed, acceleration, floor and jumping.")]
        public AgesCommonSettings common = new AgesCommonSettings();
        [Tooltip("Crouch height, speed and acceleration.")]
        public AgesStanceSettings stance = new AgesStanceSettings();
        [SerializeReference]
        [Tooltip("Movement modes of the character, such as walking and falling, each with its own settings.")]
        public List<AgesModeSettings> modes = new List<AgesModeSettings>
        {
            new AgesWalkingModeSettings(),
            new AgesFallingModeSettings(),
        };
        [Tooltip("Curves that layered moves can refer to by name.")]
        public List<AgesSetCurve> curves = new List<AgesSetCurve>();

        [SerializeField, HideInInspector] ulong assetId;
        static ulong s_RuntimeIds = 1;

        byte[] _cooked;

        /// <summary>The id the set is registered with: from the asset's GUID, or a runtime one.</summary>
        public ulong Id
        {
            get
            {
#if UNITY_EDITOR
                // A new asset may be used before it is ever validated.
                SyncAssetId();
#endif
                if (assetId == 0) assetId = 0xA6E5000000000000UL | s_RuntimeIds++;
                return assetId;
            }
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            Invalidate();
            SyncAssetId();
        }

        // The id of a saved asset comes from its GUID, so it is the same in every run.
        void SyncAssetId()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (string.IsNullOrEmpty(path)) return;
            ulong id = Fnv64(UnityEditor.AssetDatabase.AssetPathToGUID(path));
            if (id != assetId)
            {
                assetId = id;
                UnityEditor.EditorUtility.SetDirty(this);
            }
        }
#endif

        static ulong Fnv64(string s)
        {
            ulong h = 14695981039346656037UL;
            foreach (char c in s) h = unchecked((h ^ (byte)c) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }

        /// <summary>Drops the cached cook after an edit.</summary>
        public void Invalidate() => _cooked = null;

        public AgesModeSettings Mode(string modeName) => modes.Find(m => m != null && m.name == modeName);

        public T Mode<T>() where T : AgesModeSettings
        {
            foreach (var m in modes)
                if (m is T t) return t;
            return null;
        }

        /// <summary>Cooks (if needed) and registers the set with the library. MAIN.</summary>
        public void Register()
        {
            if (_cooked == null) _cooked = Cook();
            MoveSystem.RegisterAsset(Id, _cooked);
        }

        /// <summary>Re-cooks and re-registers after an edit, while characters may be using the set.</summary>
        public void Reapply()
        {
            Invalidate();
            Register();
        }

        /// <summary>set_cook: validates and serialises the set. Throws with the library's reason.</summary>
        public unsafe byte[] Cook()
        {
            MoveSystem.Open();
            int modeCount = 0;
            foreach (var m in modes)
                if (m != null) modeCount++;
            var modeDescs = AgesCook.Array<AgesMoveModeDesc>(modeCount);
            int i = 0;
            foreach (var m in modes)
            {
                if (m == null) continue;
                modeDescs[i++] = new AgesMoveModeDesc
                {
                    name_id = AgesMoveConvert.Name(m.name), kind = m.Kind, settings = m.Cook(), tags = AgesMoveConvert.Tags(m.tags),
                };
            }

            var curveDescs = AgesCook.Array<AgesMoveCurveDesc>(curves.Count);
            for (int c = 0; c < curves.Count; c++)
                curveDescs[c] = Bake(curves[c]);

            var desc = new AgesMoveSetDesc
            {
                size = (uint)sizeof(AgesMoveSetDesc), version = AgesMoveH.AGES_MOVE_SET_DESC_VERSION,
                modes = modeDescs, mode_count = (uint)modeCount,
                default_mode = AgesMoveConvert.Name(defaultMode),
                common_settings = common.Cook(), stance_settings = stance.Cook(),
                curves = curveDescs, curve_count = (uint)curves.Count,
            };

            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                var writer = new AgesWriter
                {
                    user = (void*)GCHandle.ToIntPtr(pin),
                    write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                };
                int r = MoveSystem.Handle.Api.set_cook(MoveSystem.Handle.Context, &desc, &writer);
                AgesHost.DrainLog();
                AgesCore.Check(r, $"set_cook({name})");
                return stream.ToArray();
            }
            finally { pin.Free(); }
        }

        static unsafe AgesMoveCurveDesc Bake(AgesSetCurve curve)
        {
            int n = Mathf.Clamp(curve.samples, 2, (int)AgesMoveH.AGES_MOVE_MAX_CURVE_SAMPLES);
            int components = curve.vector ? 3 : 1;
            float* samples = AgesCook.Array<float>(n * components);
            Range(curve.x, out float t0, out float t1);
            for (int s = 0; s < n; s++)
            {
                float t = Mathf.Lerp(t0, t1, s / (float)(n - 1));
                samples[s * components] = curve.x.Evaluate(t);
                if (!curve.vector) continue;
                samples[s * components + 1] = curve.y.Evaluate(t);
                samples[s * components + 2] = curve.z.Evaluate(t);
            }
            return new AgesMoveCurveDesc
            {
                id = AgesMoveConvert.Name(curve.name), components = (uint)components, sample_count = (uint)n, t0 = t0, t1 = t1,
                samples = samples,
            };
        }

        static void Range(AnimationCurve c, out float t0, out float t1)
        {
            t0 = 0;
            t1 = 1;
            if (c == null || c.length == 0) return;
            t0 = c[0].time;
            t1 = c[c.length - 1].time;
            if (t1 <= t0) t1 = t0 + 1;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        unsafe delegate int WriteFn(void* user, void* data, ulong size);
        static readonly unsafe WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static unsafe int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }
    }
}

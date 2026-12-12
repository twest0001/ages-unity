// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The frame of docs/systems/cine/DESIGN.md section 4.3: advance, answer captures,
// evaluate, apply. Main thread for now; evaluate moves into a job with the
// appliers (track D step 5).
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Cine
{
    [AddComponentMenu("")]
    [ExecuteAlways]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed unsafe partial class CinematicWorld : MonoBehaviour
    {
        internal sealed class Instance
        {
            public CinematicPlayer Owner;
            public AgesCinePlayer Id;
            public CookedSequence Cooked;
            public AgesCineSlotDesc[] Slots;
            public AgesCineBindingDesc[] Bindings;
            public GameObject[] Objects;           // per linked binding
            public GameObject[] Spawned;
            public double[][] Saved;               // per slot: the value to restore
            public Camera[] SavedCameras;          // per slot: Camera.main when the cut began
            public Camera[] CutCameras;            // per slot: the camera the cut switched to
            public CameraBlend[] Blends;           // per slot: pose override of an eased cut in progress
            public float Fade;                     // 0 clear, 1 fully covered
            public AnimationSlot[] Animations;     // per slot, created on first sample
            public AudioSource[][] Sources;        // per slot, one per sample
            public uint ValueCount, SampleCount;
            public double TicksPerSecond;
        }

        /// <summary>The authored pose of a camera that an eased cut moved, kept so the next frame can undo it.</summary>
        internal struct CameraBlend
        {
            public Camera Camera;
            public Vector3 Position;
            public Quaternion Rotation;
            public float FieldOfView;
        }

        static CinematicWorld s_Current;

        /// <summary>The world if it exists; teardown must not create one.</summary>
        internal static CinematicWorld Existing => s_Current;

        internal static CinematicWorld Current
        {
            get
            {
                if (s_Current) return s_Current;
                var go = new GameObject("AGES Cinematic World") { hideFlags = HideFlags.HideAndDontSave };
                if (Application.isPlaying) DontDestroyOnLoad(go);
                return s_Current = go.AddComponent<CinematicWorld>();
            }
        }

        /// <summary>
        /// A world made outside Play mode, for scrub preview: stepped by hand, and it fires no events,
        /// raises no finished callbacks, triggers no audio cues and plays no audio clips.
        /// </summary>
        internal bool Preview { get; private set; }

#if UNITY_EDITOR
        // The hidden world survives Play mode changes and domain reloads, and a reload never calls OnDestroy:
        // destroy it first, so its native lists are freed and the next one starts clean.
        [UnityEditor.InitializeOnLoadMethod]
        static void HookReload()
        {
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += DestroyWorld;
            UnityEditor.EditorApplication.quitting += DestroyWorld;
        }

        static void DestroyWorld()
        {
            if (s_Current) DestroyImmediate(s_Current.gameObject);
            s_Current = null;
        }
#endif

        internal static void Kill(UnityEngine.Object o)
        {
            if (!o) return;
            if (Application.isPlaying) Destroy(o); else DestroyImmediate(o);
        }

        readonly List<Instance> _instances = new List<Instance>();
        readonly Dictionary<ulong, Instance> _byId = new Dictionary<ulong, Instance>();
        readonly HashSet<ulong> _registered = new HashSet<ulong>();
        readonly double[] _scratch = new double[9];

        NativeList<AgesCinePlayer> _players;
        NativeList<uint> _valueBase, _sampleBase, _slotBase, _sampleCounts, _flags;
        NativeList<double> _values;
        NativeList<AgesCineSample> _samples;
        NativeArray<AgesCineRecord> _records;

        void Awake() => Preview = !Application.isPlaying;

        // OnEnable and OnDisable rather than Awake and OnDestroy: a domain reload disables the world but never
        // destroys it, and the lists would leak.
        void OnEnable()
        {
            if (_players.IsCreated) return;
            _players = new NativeList<AgesCinePlayer>(Allocator.Persistent);
            _valueBase = new NativeList<uint>(Allocator.Persistent);
            _sampleBase = new NativeList<uint>(Allocator.Persistent);
            _slotBase = new NativeList<uint>(Allocator.Persistent);
            _sampleCounts = new NativeList<uint>(Allocator.Persistent);
            _flags = new NativeList<uint>(Allocator.Persistent);
            _values = new NativeList<double>(Allocator.Persistent);
            _samples = new NativeList<AgesCineSample>(Allocator.Persistent);
            _records = new NativeArray<AgesCineRecord>(256, Allocator.Persistent);
        }

        void OnDisable()
        {
            while (_instances.Count > 0) Remove(_instances[_instances.Count - 1]);
            if (!_players.IsCreated) return;
            _players.Dispose(); _valueBase.Dispose(); _sampleBase.Dispose(); _slotBase.Dispose();
            _sampleCounts.Dispose(); _flags.Dispose(); _values.Dispose(); _samples.Dispose(); _records.Dispose();
        }

        // ---- setup ----------------------------------------------------------

        void Register(CookedSequence cooked)
        {
            foreach (var child in cooked.Children) Register(child);
            if (!_registered.Add(cooked.ContentHash)) return;
            var handle = CineSystem.Handle;
            // The library outlives Play sessions, so an earlier world may have registered it.
            var known = new AgesCineAssetInfo { size = (uint)sizeof(AgesCineAssetInfo), version = 1 };
            if (handle.Api.asset_info(handle.Context, cooked.ContentHash, &known) != AgesAbiH.AGES_ERR_NOT_FOUND) return;
            fixed (byte* p = cooked.Blob)
                AgesCore.Check(handle.Api.asset_register(handle.Context, cooked.ContentHash, p,
                                                         (ulong)cooked.Blob.Length), "asset_register");
        }

        internal Instance Add(CinematicPlayer owner)
        {
            if (!CineSystem.TryOpen()) return null;
            var handle = CineSystem.Handle;
            handle.Complete();
            var inst = new Instance { Owner = owner, Cooked = CineCooker.Cook(owner.sequence) };
            Register(inst.Cooked);
            ulong asset = inst.Cooked.ContentHash;

            var desc = new AgesCinePlayerDesc
            {
                size = (uint)sizeof(AgesCinePlayerDesc), version = 1, asset = asset,
                finish = owner.holdOnFinish ? AgesCineH.AGES_CINE_FINISH_HOLD : AgesCineH.AGES_CINE_FINISH_RESTORE,
            };
            AgesCinePlayer id;
            AgesCore.Check(handle.Api.player_create(handle.Context, &desc, &id), "player_create");
            inst.Id = id;

            var info = new AgesCineAssetInfo { size = (uint)sizeof(AgesCineAssetInfo), version = 1 };
            AgesCore.Check(handle.Api.asset_info(handle.Context, asset, &info), "asset_info");
            inst.ValueCount = info.value_count;
            inst.SampleCount = info.sample_count;
            inst.TicksPerSecond = (double)info.tick_rate.num / info.tick_rate.den;

            inst.Slots = new AgesCineSlotDesc[info.slot_count];
            uint n;
            fixed (AgesCineSlotDesc* p = inst.Slots)
                AgesCore.Check(handle.Api.asset_slots(handle.Context, asset, p, info.slot_count, &n), "asset_slots");
            inst.Bindings = new AgesCineBindingDesc[info.binding_count];
            fixed (AgesCineBindingDesc* p = inst.Bindings)
                AgesCore.Check(handle.Api.asset_bindings(handle.Context, asset, p, info.binding_count, &n),
                               "asset_bindings");

            inst.Objects = new GameObject[info.binding_count];
            inst.Spawned = new GameObject[info.binding_count];
            for (int i = 0; i < inst.Bindings.Length; i++)
                if ((inst.Bindings[i].flags & AgesCineH.AGES_CINE_BINDING_SPAWNABLE) == 0)
                    inst.Objects[i] = owner.Resolve(inst.Bindings[i].name_id);
            inst.Saved = new double[info.slot_count][];
            inst.SavedCameras = new Camera[info.slot_count];
            inst.CutCameras = new Camera[info.slot_count];
            inst.Blends = new CameraBlend[info.slot_count];
            inst.Animations = new AnimationSlot[info.slot_count];
            inst.Sources = new AudioSource[info.slot_count][];

            _instances.Add(inst);
            _byId[id.id] = inst;
            return inst;
        }

        internal void Remove(Instance inst)
        {
            if (inst == null || !_instances.Remove(inst)) return;
            _byId.Remove(inst.Id.id);
            for (int s = 0; s < inst.Slots.Length; s++) Restore(inst, s);
            ReleaseMedia(inst);
            foreach (var go in inst.Spawned)
                if (go) Kill(go);
            var handle = CineSystem.Handle;
            if (!handle.IsAttached) return;
            handle.Complete();
            handle.Api.player_destroy(handle.Context, inst.Id);
        }

        // ---- transport ------------------------------------------------------

        internal void Play(Instance inst, float rate, int loopMode, int loopCount)
        {
            var handle = CineSystem.Handle;
            handle.Complete();
            var p = new AgesCinePlayParams
            {
                size = (uint)sizeof(AgesCinePlayParams), version = 1,
                rate = rate, loop_mode = loopMode, loop_count = loopCount,
            };
            AgesCore.Check(handle.Api.player_play(handle.Context, inst.Id, &p), "player_play");
        }

        internal void Pause(Instance inst) =>
            AgesCore.Check(CineSystem.Handle.Api.player_pause(CineSystem.Handle.Context, inst.Id), "player_pause");

        internal void Stop(Instance inst) =>
            AgesCore.Check(CineSystem.Handle.Api.player_stop(CineSystem.Handle.Context, inst.Id), "player_stop");

        internal void SetTime(Instance inst, double seconds, bool scrub)
        {
            double ticks = seconds * inst.TicksPerSecond;
            var time = new AgesCineTime
            {
                tick = (int)Math.Floor(ticks), subframe = (float)(ticks - Math.Floor(ticks)),
            };
            var handle = CineSystem.Handle;
            AgesCore.Check(handle.Api.player_set_time(handle.Context, inst.Id, time,
                scrub ? AgesCineH.AGES_CINE_SET_SCRUB : AgesCineH.AGES_CINE_SET_JUMP), "player_set_time");
        }

        // ---- frame ----------------------------------------------------------

        void LateUpdate()
        {
            if (Application.isPlaying) Step(Time.deltaTime);
        }

        /// <summary>One frame: advance by `dt` seconds, answer captures, evaluate and apply.</summary>
        internal void Step(float dt)
        {
            if (_instances.Count == 0) return;
            var handle = CineSystem.Handle;
            if (!handle.IsAttached) return;
            handle.Complete();

            uint count;
            int r = handle.Api.advance(handle.Context, dt,
                (AgesCineRecord*)_records.GetUnsafePtr(), (uint)_records.Length, &count);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                // Nothing changed; grow and run the same step again.
                _records.Dispose();
                _records = new NativeArray<AgesCineRecord>(Mathf.NextPowerOfTwo((int)count), Allocator.Persistent);
                r = handle.Api.advance(handle.Context, dt,
                    (AgesCineRecord*)_records.GetUnsafePtr(), (uint)_records.Length, &count);
            }
            AgesCore.Check(r, "advance");
            for (int i = 0; i < count; i++) Handle(_records[i]);

            Evaluate(handle);
        }

        void Evaluate(SystemHandle<AgesCineApi> handle)
        {
            _players.Clear(); _valueBase.Clear(); _sampleBase.Clear(); _slotBase.Clear();
            uint values = 0, samples = 0, slots = 0;
            foreach (var inst in _instances)
            {
                _players.Add(inst.Id);
                _valueBase.Add(values);
                _sampleBase.Add(samples);
                _slotBase.Add(slots);
                values += inst.ValueCount;
                samples += inst.SampleCount;
                slots += (uint)inst.Slots.Length;
            }
            _values.ResizeUninitialized((int)values);
            _samples.ResizeUninitialized((int)samples);
            _sampleCounts.ResizeUninitialized((int)slots);
            _flags.ResizeUninitialized((int)slots);

            var batch = new AgesCineEvalBatch
            {
                size = (uint)sizeof(AgesCineEvalBatch), version = 1,
                players = (AgesCinePlayer*)_players.GetUnsafePtr(),
                value_base = (uint*)_valueBase.GetUnsafePtr(),
                sample_base = (uint*)_sampleBase.GetUnsafePtr(),
                slot_base = (uint*)_slotBase.GetUnsafePtr(),
                values = (double*)_values.GetUnsafePtr(),
                samples = (AgesCineSample*)_samples.GetUnsafePtr(),
                sample_counts = (uint*)_sampleCounts.GetUnsafePtr(),
                slot_flags = (uint*)_flags.GetUnsafePtr(),
                count = (uint)_players.Length,
                value_capacity = values, sample_capacity = samples, slot_capacity = slots,
            };
            AgesCore.Check(handle.Api.evaluate(handle.Context, &batch, 0, batch.count), "evaluate");

            for (int i = 0; i < _instances.Count; i++) Apply(_instances[i], i);
        }

        // ---- records --------------------------------------------------------

        void Handle(in AgesCineRecord record)
        {
            if (!_byId.TryGetValue(record.player.id, out var inst)) return;
            if (Preview && (record.type == AgesCineH.AGES_CINE_RECORD_EVENT || record.type == AgesCineH.AGES_CINE_RECORD_FINISHED
                            || record.type == AgesCineH.AGES_CINE_RECORD_TRIGGER)) return;
            switch (record.type)
            {
                case AgesCineH.AGES_CINE_RECORD_CAPTURE: Capture(inst, record.slot); break;
                case AgesCineH.AGES_CINE_RECORD_RESTORE: Restore(inst, record.slot); break;
                case AgesCineH.AGES_CINE_RECORD_RELEASE:
                    inst.Saved[record.slot] = null;
                    inst.SavedCameras[record.slot] = null;
                    inst.CutCameras[record.slot] = null;
                    break;
                case AgesCineH.AGES_CINE_RECORD_EVENT:
                    if (inst.Cooked.EventNames.TryGetValue(record.id, out var name))
                        inst.Owner.eventFired.Invoke(name, record.payload_int, record.payload_float);
                    break;
                case AgesCineH.AGES_CINE_RECORD_SPAWN:
                {
                    var prefab = inst.Owner.Resolve(inst.Bindings[record.binding].name_id);
                    if (!prefab) break;
                    var go = Instantiate(prefab, inst.Owner.transform);
                    inst.Spawned[record.binding] = go;
                    inst.Objects[record.binding] = go;
                    break;
                }
                case AgesCineH.AGES_CINE_RECORD_DESPAWN:
                    if (inst.Spawned[record.binding]) Kill(inst.Spawned[record.binding]);
                    inst.Spawned[record.binding] = null;
                    inst.Objects[record.binding] = null;
                    break;
                case AgesCineH.AGES_CINE_RECORD_TRIGGER:
                    PlayTrigger(inst, record.id);
                    break;
                case AgesCineH.AGES_CINE_RECORD_FINISHED: inst.Owner.finished.Invoke(); break;
            }
        }

        static GameObject Target(Instance inst, in AgesCineSlotDesc slot) =>
            slot.binding >= 0 ? inst.Objects[slot.binding] : null;

        void Capture(Instance inst, int s)
        {
            var slot = inst.Slots[s];
            if (slot.kind == AgesCineH.AGES_CINE_SLOT_CAMERA_CUT) { inst.SavedCameras[s] = Camera.main; return; }
            if (slot.kind != AgesCineH.AGES_CINE_SLOT_VALUE) return;
            var go = Target(inst, slot);
            if (!go) return;
            var v = new double[slot.component_count];
            switch ((CineTrackType)slot.track_type)
            {
                case CineTrackType.Transform:
                {
                    var t = go.transform;
                    Vector3 p = t.localPosition, e = t.localEulerAngles, sc = t.localScale;
                    v[0] = p.x; v[1] = p.y; v[2] = p.z;
                    v[3] = e.x; v[4] = e.y; v[5] = e.z;
                    v[6] = sc.x; v[7] = sc.y; v[8] = sc.z;
                    break;
                }
                case CineTrackType.Activation: v[0] = go.activeSelf ? 1 : 0; break;
                case CineTrackType.Visibility:
                {
                    var renderer = go.GetComponentInChildren<Renderer>();
                    v[0] = renderer && renderer.enabled ? 1 : 0;
                    break;
                }
                default:
                {
                    var target = go.GetComponent<ICinematicPropertyTarget>();
                    if (target == null || !target.TryGet(slot.property_id, _scratch, v.Length)) return;
                    Array.Copy(_scratch, v, v.Length);
                    break;
                }
            }
            inst.Saved[s] = v;
            var handle = CineSystem.Handle;
            fixed (double* p = v)
                AgesCore.Check(handle.Api.player_set_initial(handle.Context, inst.Id, (uint)s, p, (uint)v.Length),
                               "player_set_initial");
        }

        void Restore(Instance inst, int s)
        {
            var slot = inst.Slots[s];
            UnwindBlend(inst, s);
            if (slot.kind == AgesCineH.AGES_CINE_SLOT_VALUE && (CineTrackType)slot.track_type == CineTrackType.Fade)
            {
                inst.Fade = 0f;
                return;
            }
            if (slot.kind == AgesCineH.AGES_CINE_SLOT_ANIMATION)
            {
                // Dropping the graph hands the Animator back to its controller.
                inst.Animations[s]?.Dispose();
                inst.Animations[s] = null;
                return;
            }
            if (slot.kind == AgesCineH.AGES_CINE_SLOT_CAMERA_CUT)
            {
                // Camera.main cannot find the original while it is disabled, so use what was stored.
                SwitchCamera(inst.CutCameras[s], inst.SavedCameras[s]);
                inst.SavedCameras[s] = null;
                inst.CutCameras[s] = null;
                return;
            }
            var saved = inst.Saved[s];
            if (saved == null) return;
            Write(inst, slot, saved, 0);
            inst.Saved[s] = null;
        }

        // ---- apply ----------------------------------------------------------

        void Apply(Instance inst, int index)
        {
            int slotBase = (int)_slotBase[index];
            // Undo last frame's eased-cut pose first, so the tracks below write the authored pose.
            for (int s = 0; s < inst.Slots.Length; s++) UnwindBlend(inst, s);
            for (int s = 0; s < inst.Slots.Length; s++)
            {
                var slot = inst.Slots[s];
                if (slot.kind == AgesCineH.AGES_CINE_SLOT_CAMERA_CUT) continue;  // after every pose is written
                if ((_flags[slotBase + s] & AgesCineH.AGES_CINE_OUT_WRITTEN) == 0)
                {
                    if (slot.kind == AgesCineH.AGES_CINE_SLOT_AUDIO && !Preview) StopAudio(inst, s);
                    continue;
                }
                if (slot.kind == AgesCineH.AGES_CINE_SLOT_VALUE)
                {
                    int at = (int)(_valueBase[index] + slot.value_offset);
                    for (int c = 0; c < slot.component_count; c++) _scratch[c] = _values[at + c];
                    if ((CineTrackType)slot.track_type == CineTrackType.Fade)
                        inst.Fade = Mathf.Clamp01((float)_scratch[0]);
                    else
                        Write(inst, slot, _scratch, 0);
                }
                else if (slot.kind == AgesCineH.AGES_CINE_SLOT_ANIMATION)
                {
                    ApplyAnimation(inst, index, s, (int)_sampleCounts[slotBase + s]);
                }
                else if (slot.kind == AgesCineH.AGES_CINE_SLOT_AUDIO)
                {
                    if (!Preview) ApplyAudio(inst, index, s, (int)_sampleCounts[slotBase + s]);
                }
            }
            for (int s = 0; s < inst.Slots.Length; s++)
            {
                if (inst.Slots[s].kind != AgesCineH.AGES_CINE_SLOT_CAMERA_CUT) continue;
                if ((_flags[slotBase + s] & AgesCineH.AGES_CINE_OUT_WRITTEN) == 0) continue;
                ApplyCamera(inst, index, s, (int)_sampleCounts[slotBase + s]);
            }
        }

        static void Write(Instance inst, in AgesCineSlotDesc slot, double[] v, int at)
        {
            var go = Target(inst, slot);
            if (!go) return;
            switch ((CineTrackType)slot.track_type)
            {
                case CineTrackType.Transform:
                    var t = go.transform;
                    t.localPosition = new Vector3((float)v[at], (float)v[at + 1], (float)v[at + 2]);
                    t.localEulerAngles = new Vector3((float)v[at + 3], (float)v[at + 4], (float)v[at + 5]);
                    t.localScale = new Vector3((float)v[at + 6], (float)v[at + 7], (float)v[at + 8]);
                    break;
                case CineTrackType.Activation:
                    if (go.activeSelf != v[at] > 0.5) go.SetActive(v[at] > 0.5);
                    break;
                case CineTrackType.Visibility:
                    foreach (var renderer in go.GetComponentsInChildren<Renderer>(true))
                        renderer.enabled = v[at] > 0.5;
                    break;
                default:
                    go.GetComponent<ICinematicPropertyTarget>()
                      ?.Set(slot.property_id, v, (int)slot.component_count);
                    break;
            }
        }

        // The heavier camera is the active one. While another camera still has weight (an eased cut), the
        // active camera's pose and field of view are moved toward it by that camera's share of the weight.
        // The authored pose is kept and put back at the start of the next frame (UnwindBlend).
        void ApplyCamera(Instance inst, int index, int s, int count)
        {
            int at = (int)_sampleBase[index] + inst.Slots[s].sample_offset;
            int best = -1, second = -1;
            for (int i = 0; i < count; i++)
            {
                if (best < 0 || _samples[at + i].weight > _samples[at + best].weight) { second = best; best = i; }
                else if (second < 0 || _samples[at + i].weight > _samples[at + second].weight) second = i;
            }
            if (best < 0) return;
            var camera = CameraOf(inst, _samples[at + best].clip_id);
            if (!camera) return;
            var from = inst.CutCameras[s] ? inst.CutCameras[s] : inst.SavedCameras[s];
            if (camera != from || !camera.enabled)
            {
                SwitchCamera(from, camera);
                inst.CutCameras[s] = camera;
            }
            if (second < 0) return;
            var other = CameraOf(inst, _samples[at + second].clip_id);
            if (!other || other == camera) return;
            float wb = _samples[at + best].weight, wo = _samples[at + second].weight;
            if (wb + wo <= 1e-6f) return;
            float t = Mathf.Clamp01(wo / (wb + wo));
            var tr = camera.transform;
            inst.Blends[s] = new CameraBlend
            {
                Camera = camera, Position = tr.position, Rotation = tr.rotation, FieldOfView = camera.fieldOfView,
            };
            tr.SetPositionAndRotation(Vector3.Lerp(tr.position, other.transform.position, t),
                                      Quaternion.Slerp(tr.rotation, other.transform.rotation, t));
            if (!camera.orthographic && !other.orthographic)
                camera.fieldOfView = Mathf.Lerp(camera.fieldOfView, other.fieldOfView, t);
        }

        static Camera CameraOf(Instance inst, uint binding)
        {
            if (binding >= inst.Objects.Length) return null;
            var go = inst.Objects[binding];
            return go ? go.GetComponent<Camera>() : null;
        }

        static void UnwindBlend(Instance inst, int s)
        {
            var blend = inst.Blends[s];
            if (!blend.Camera) { inst.Blends[s] = default; return; }
            blend.Camera.transform.SetPositionAndRotation(blend.Position, blend.Rotation);
            blend.Camera.fieldOfView = blend.FieldOfView;
            inst.Blends[s] = default;
        }

        // ---- fade -----------------------------------------------------------

        /// <summary>The strongest fade of any playing sequence, 0 to 1.</summary>
        internal float FadeAmount
        {
            get
            {
                float fade = 0f;
                foreach (var inst in _instances) fade = Mathf.Max(fade, inst.Fade);
                return fade;
            }
        }

        void OnGUI()
        {
            float fade = 0f;
            Color color = Color.black;
            foreach (var inst in _instances)
                if (inst.Fade > fade) { fade = inst.Fade; color = inst.Owner.fadeColor; }
            if (fade <= 0.001f || Event.current.type != EventType.Repaint) return;
            var previous = GUI.color;
            GUI.depth = -10000;
            GUI.color = new Color(color.r, color.g, color.b, fade);
            GUI.DrawTexture(new Rect(0, 0, Screen.width, Screen.height), Texture2D.whiteTexture);
            GUI.color = previous;
        }

        static void SwitchCamera(Camera from, Camera to)
        {
            if (from && from != to) from.enabled = false;
            if (to) to.enabled = true;
        }
    }
}

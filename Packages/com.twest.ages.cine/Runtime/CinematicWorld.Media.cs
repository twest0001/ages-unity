// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Animation and audio samples. Clips on one slot are mixed in a manually
// evaluated PlayableGraph; layer masks and additive layers are not applied yet.
using System;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

namespace Ages.Cine
{
    internal sealed unsafe partial class CinematicWorld
    {
        const float AudioDriftSeconds = 0.15f;

        internal sealed class AnimationSlot
        {
            const int Inputs = (int)AgesCineH.AGES_CINE_MAX_SAMPLES;
            PlayableGraph _graph;
            AnimationPlayableOutput _output;
            AnimationMixerPlayable _mixer;
            readonly AnimationClip[] _clips = new AnimationClip[Inputs];
            readonly AnimationClipPlayable[] _playables = new AnimationClipPlayable[Inputs];

            public AnimationSlot(Animator animator)
            {
                _graph = PlayableGraph.Create("AGES Cinematic");
                _graph.SetTimeUpdateMode(DirectorUpdateMode.Manual);
                _output = AnimationPlayableOutput.Create(_graph, "Cinematic", animator);
                _mixer = AnimationMixerPlayable.Create(_graph, Inputs);
                _output.SetSourcePlayable(_mixer);
            }

            public void Set(int input, AnimationClip clip, double time, float weight)
            {
                if (_clips[input] != clip)
                {
                    if (_playables[input].IsValid())
                    {
                        _graph.Disconnect(_mixer, input);
                        _playables[input].Destroy();
                    }
                    _clips[input] = clip;
                    if (clip)
                    {
                        _playables[input] = AnimationClipPlayable.Create(_graph, clip);
                        _graph.Connect(_playables[input], 0, _mixer, input);
                    }
                }
                if (clip) _playables[input].SetTime(time);
                _mixer.SetInputWeight(input, clip ? weight : 0f);
            }

            public void Evaluate(float totalWeight)
            {
                // Below full weight the Animator's own pose shows through.
                _output.SetWeight(Mathf.Clamp01(totalWeight));
                _graph.Evaluate(0f);
            }

            public void Dispose()
            {
                if (_graph.IsValid()) _graph.Destroy();
            }
        }

        void ApplyAnimation(Instance inst, int index, int s, int count)
        {
            var slot = inst.Slots[s];
            var go = Target(inst, slot);
            if (!go || count == 0) return;
            int at = (int)_sampleBase[index] + slot.sample_offset;

            var animator = go.GetComponentInChildren<Animator>();
            if (!animator)
            {
                // No Animator: sample the heaviest clip straight onto the hierarchy.
                int best = 0;
                for (int i = 1; i < count; i++)
                    if (_samples[at + i].weight > _samples[at + best].weight) best = i;
                if (inst.Cooked.Animations.TryGetValue(_samples[at + best].clip_id, out var only) && only)
                    only.SampleAnimation(go, _samples[at + best].time_seconds);
                return;
            }

            var graph = inst.Animations[s] ?? (inst.Animations[s] = new AnimationSlot(animator));
            float total = 0f;
            for (int i = 0; i < count; i++) total += _samples[at + i].weight;
            float scale = total > 0f ? 1f / total : 0f; // the output weight carries a partial total
            for (int i = 0; i < (int)AgesCineH.AGES_CINE_MAX_SAMPLES; i++)
            {
                AnimationClip clip = null;
                if (i < count) inst.Cooked.Animations.TryGetValue(_samples[at + i].clip_id, out clip);
                if (clip) graph.Set(i, clip, _samples[at + i].time_seconds, _samples[at + i].weight * scale);
                else graph.Set(i, null, 0, 0f);
            }
            graph.Evaluate(total);
        }

        AudioSource NewSource(Instance inst, GameObject at)
        {
            var go = new GameObject("Cinematic Audio") { hideFlags = HideFlags.DontSave };
            go.transform.SetParent((at ? at : inst.Owner.gameObject).transform, false);
            var source = go.AddComponent<AudioSource>();
            source.playOnAwake = false;
            source.spatialBlend = at ? 1f : 0f;
            return source;
        }

        /// <summary>Playhead in seconds and whether the player is playing or paused, from the library.</summary>
        internal bool TryInfo(Instance inst, out double seconds, out bool playing, out bool paused)
        {
            seconds = 0; playing = paused = false;
            var handle = CineSystem.Handle;
            if (inst == null || !handle.IsAttached) return false;
            var info = new AgesCinePlayerInfo { size = (uint)sizeof(AgesCinePlayerInfo), version = 1 };
            if (handle.Api.player_info(handle.Context, inst.Id, &info) != 0) return false;
            seconds = (info.time.tick + (double)info.time.subframe) / Math.Max(1e-9, inst.TicksPerSecond);
            playing = info.status == AgesCineH.AGES_CINE_STATUS_PLAYING;
            paused = info.status == AgesCineH.AGES_CINE_STATUS_PAUSED;
            return true;
        }

        void ApplyAudio(Instance inst, int index, int s, int count)
        {
            var slot = inst.Slots[s];
            int at = (int)_sampleBase[index] + slot.sample_offset;
            var sources = inst.Sources[s] ?? (inst.Sources[s] = new AudioSource[(int)AgesCineH.AGES_CINE_MAX_SAMPLES]);
            var handle = CineSystem.Handle;
            var info = new AgesCinePlayerInfo { size = (uint)sizeof(AgesCinePlayerInfo), version = 1 };
            AgesCore.Check(handle.Api.player_info(handle.Context, inst.Id, &info), "player_info");
            bool playing = info.status == AgesCineH.AGES_CINE_STATUS_PLAYING;

            for (int i = 0; i < sources.Length; i++)
            {
                AudioClip clip = null;
                if (i < count) inst.Cooked.Audio.TryGetValue(_samples[at + i].clip_id, out clip);
                var source = sources[i];
                if (!clip)
                {
                    if (source) source.Stop();
                    continue;
                }
                var sample = _samples[at + i];
                if (!source) source = sources[i] = NewSource(inst, Target(inst, slot));
                float time = Mathf.Clamp(sample.time_seconds, 0f, Mathf.Max(0f, clip.length - 0.001f));
                source.volume = sample.weight;
                source.pitch = Mathf.Abs(sample.rate * info.rate);
                if (!playing)
                {
                    source.Pause();
                    continue;
                }
                if (source.clip != clip || !source.isPlaying)
                {
                    source.clip = clip;
                    source.time = time;
                    source.Play();
                }
                else if (Mathf.Abs(source.time - time) > AudioDriftSeconds)
                {
                    source.time = time;
                }
            }
        }

        void PlayTrigger(Instance inst, uint clipId)
        {
            if (!inst.Cooked.Audio.TryGetValue(clipId, out var clip) || !clip) return;
            // Triggers share one source per instance, apart from the sample slots.
            if (!_triggers.TryGetValue(inst, out var source) || !source)
                _triggers[inst] = source = NewSource(inst, null);
            source.PlayOneShot(clip);
        }

        static void StopAudio(Instance inst, int s)
        {
            var sources = inst.Sources[s];
            if (sources == null) return;
            foreach (var source in sources)
                if (source) source.Stop();
        }

        void ReleaseMedia(Instance inst)
        {
            foreach (var animation in inst.Animations) animation?.Dispose();
            foreach (var sources in inst.Sources)
            {
                if (sources == null) continue;
                foreach (var source in sources)
                    if (source) Destroy(source.gameObject);
            }
            if (_triggers.TryGetValue(inst, out var trigger) && trigger) Destroy(trigger.gameObject);
            _triggers.Remove(inst);
        }

        readonly System.Collections.Generic.Dictionary<Instance, AudioSource> _triggers =
            new System.Collections.Generic.Dictionary<Instance, AudioSource>();
    }
}

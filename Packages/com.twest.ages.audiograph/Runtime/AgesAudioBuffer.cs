// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Collections;
using UnityEngine;

namespace Ages.Audiograph
{
    /// <summary>
    /// PCM that wave players read: an AudioClip (its decoded samples) or samples
    /// made in code.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Audio Graph/Audio Buffer", fileName = "AudioBuffer")]
    [Icon("Packages/com.twest.ages.audiograph/Editor/Icons/AudioBuffer.png")]
    [HelpURL("https://github.com/twest0001/ages-unity/blob/main/docs/systems/audiograph/DESIGN.md")]
    public sealed class AgesAudioBuffer : ScriptableObject
    {
        [Tooltip("Decompress On Load clips only: streamed clips cannot be read.")]
        [SerializeField] AudioClip clip;

        // The asset's GUID hash, kept in step by the editor, so that compiled graphs
        // can name the buffer in every session and in players.
        [SerializeField, HideInInspector] long id;

        float[] _code;
        int _codeChannels, _codeRate;

        public AudioClip Clip
        {
            get => clip;
            set => clip = value;
        }

        /// <summary>The id graphs and wave player inputs name this buffer by.</summary>
        public ulong Id
        {
            get
            {
#if UNITY_EDITOR
                SyncId();
#endif
                if (id == 0) id = unchecked((long)AgesAudioGraph.StableId($"buffer:{name}:{GetEntityId()}"));
                return unchecked((ulong)id);
            }
        }

        public static ulong IdForGuid(string guid) => AgesAudioGraph.StableId("buffer:" + guid);

#if UNITY_EDITOR
        void SyncId()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (string.IsNullOrEmpty(path)) return;
            long want = unchecked((long)IdForGuid(UnityEditor.AssetDatabase.AssetPathToGUID(path)));
            if (id == want) return;
            id = want;
            UnityEditor.EditorUtility.SetDirty(this);
        }

        void OnValidate() => SyncId();
#endif

        /// <summary>Samples made in code (interleaved), instead of a clip.</summary>
        public void SetSamples(float[] samples, int channels, int sampleRate)
        {
            _code = samples;
            _codeChannels = channels;
            _codeRate = sampleRate;
        }

        public int Channels => _code != null ? _codeChannels : clip != null ? clip.channels : 0;
        public int SampleRate => _code != null ? _codeRate : clip != null ? clip.frequency : 0;
        public long Frames => _code != null ? _code.Length / Math.Max(1, _codeChannels) : clip != null ? clip.samples : 0;

        /// <summary>
        /// Copy the interleaved samples into `into` (Frames * Channels floats).
        /// The world owns that memory: it must outlive the library's registration.
        /// </summary>
        public void CopyTo(NativeArray<float> into)
        {
            if (_code != null) into.CopyFrom(_code);
            else if (!clip.GetData(into.AsSpan(), 0))
                throw new InvalidOperationException(
                    $"{name}: AudioClip.GetData failed. Set the clip's load type to Decompress On Load.");
        }
    }
}

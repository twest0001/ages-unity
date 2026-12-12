// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>One repeatedly spawned sound around the listener. Angles are in degrees.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Ambience Layer", fileName = "Layer")]
    public sealed class AmbienceLayer : ScriptableObject
    {
        public AudioClip clip;
        public bool loopClip;
        [Min(0)] public int maxVoices = 1;
        public float volume = 1f;
        public float pitch = 1f;
        public bool randomVolume;
        public Vector2 volumeRange = new Vector2(1f, 1f);
        public bool randomPitch;
        public Vector2 pitchRange = new Vector2(1f, 1f);
        public bool fade = true;
        public bool fadeInOnRetriggerOnly;
        public Vector2 fadeIn = new Vector2(1f, 1f);
        public Vector2 fadeOut = new Vector2(1f, 1f);
        public bool respawn = true;
        public bool delayFirstSpawn;
        public Vector2 firstDelay = new Vector2(0f, 1f);
        public Vector2 spawnDelay = new Vector2(1f, 5f);
        public Vector2 distance = new Vector2(2f, 20f);
        [Tooltip("Degrees from the listener's forward, either side")] public Vector2 angle = new Vector2(0f, 180f);
        public bool clampHeight;
        public bool heightRelativeToListener = true;
        public Vector2 height = new Vector2(-2f, 2f);
        public bool cullByDistance = true;
        public bool cullIgnoresHeight;
        public bool randomSeek;
        public bool limitDuration;
        public Vector2 duration = new Vector2(5f, 10f);
        public bool rotate;
        public Vector2 azimuth = new Vector2(0f, 360f);
        public Vector2 altitude = new Vector2(0f, 0f);
        public bool placeByTrace;
        public float traceDistance = 50f;
        public Vector3 traceVector = Vector3.down;
        public bool filterByPoints;
        public string pointTag;
        [Min(0)] public int minPoints = 1;
        [Min(0f)] public float pointRadius = 5f;
    }
}

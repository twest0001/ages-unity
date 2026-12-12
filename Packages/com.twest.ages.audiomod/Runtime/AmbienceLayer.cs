// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.AudioMod
{
    /// <summary>One repeatedly spawned sound around the listener. Angles are in degrees.</summary>
    [CreateAssetMenu(menuName = "AGES/Audio Modulation/Ambience Layer", fileName = "Layer")]
    [UnityEngine.Icon("Packages/com.twest.ages.audiomod/Editor/Icons/AgesAudiomodAsset.png")]
    public sealed class AmbienceLayer : ScriptableObject
    {
        [Tooltip("Sound that is spawned repeatedly around the listener.")]
        public AudioClip clip;
        [Tooltip("Loop the clip while the spawned sound lives instead of playing it once.")]
        public bool loopClip;
        [Min(0)] public int maxVoices = 1;
        [Tooltip("Base volume of each spawned sound, from 0 (silent) to 1 (full).")]
        public float volume = 1f;
        [Tooltip("Base pitch multiplier of each spawned sound; 1 is the original pitch.")]
        public float pitch = 1f;
        [Tooltip("Pick a random volume within the range below for each spawned sound.")]
        public bool randomVolume;
        [Tooltip("Minimum (x) and maximum (y) volume used when random volume is on.")]
        public Vector2 volumeRange = new Vector2(1f, 1f);
        [Tooltip("Pick a random pitch within the range below for each spawned sound.")]
        public bool randomPitch;
        [Tooltip("Minimum (x) and maximum (y) pitch multiplier used when random pitch is on.")]
        public Vector2 pitchRange = new Vector2(1f, 1f);
        [Tooltip("Fade spawned sounds in and out instead of starting and stopping them abruptly.")]
        public bool fade = true;
        [Tooltip("Fade in only when the layer is retriggered, not when it first starts.")]
        public bool fadeInOnRetriggerOnly;
        [Tooltip("Fade-in time range in seconds, from minimum (x) to maximum (y).")]
        public Vector2 fadeIn = new Vector2(1f, 1f);
        [Tooltip("Fade-out time range in seconds, from minimum (x) to maximum (y).")]
        public Vector2 fadeOut = new Vector2(1f, 1f);
        [Tooltip("Spawn a new sound after the previous one ends instead of playing only once.")]
        public bool respawn = true;
        [Tooltip("Wait a random delay before the first spawn instead of spawning immediately.")]
        public bool delayFirstSpawn;
        [Tooltip("Minimum (x) and maximum (y) delay in seconds before the first spawn.")]
        public Vector2 firstDelay = new Vector2(0f, 1f);
        [Tooltip("Minimum (x) and maximum (y) delay in seconds between one spawn and the next.")]
        public Vector2 spawnDelay = new Vector2(1f, 5f);
        [Tooltip("Minimum (x) and maximum (y) distance in meters from the listener where sounds spawn.")]
        public Vector2 distance = new Vector2(2f, 20f);
        [Tooltip("Degrees from the listener's forward, either side")] public Vector2 angle = new Vector2(0f, 180f);
        [Tooltip("Limit the spawn height to the range below instead of leaving it unconstrained.")]
        public bool clampHeight;
        [Tooltip("Measure the spawn height from the listener instead of from world zero.")]
        public bool heightRelativeToListener = true;
        [Tooltip("Minimum (x) and maximum (y) spawn height in meters.")]
        public Vector2 height = new Vector2(-2f, 2f);
        [Tooltip("Cull sounds by their distance from the listener.")]
        public bool cullByDistance = true;
        [Tooltip("Ignore height when checking the distance used for culling.")]
        public bool cullIgnoresHeight;
        [Tooltip("Start each spawned sound at a random position in the clip.")]
        public bool randomSeek;
        [Tooltip("Stop each spawned sound after a random time within the range below.")]
        public bool limitDuration;
        [Tooltip("Minimum (x) and maximum (y) lifetime in seconds when duration is limited.")]
        public Vector2 duration = new Vector2(5f, 10f);
        [Tooltip("Choose the spawn direction within the azimuth and altitude ranges below.")]
        public bool rotate;
        [Tooltip("Minimum (x) and maximum (y) horizontal angle in degrees of the spawn direction.")]
        public Vector2 azimuth = new Vector2(0f, 360f);
        [Tooltip("Minimum (x) and maximum (y) vertical angle in degrees of the spawn direction.")]
        public Vector2 altitude = new Vector2(0f, 0f);
        [Tooltip("Cast a ray to place each sound on the surface it hits instead of in the air.")]
        public bool placeByTrace;
        [Tooltip("Maximum length in meters of the placement ray.")]
        public float traceDistance = 50f;
        [Tooltip("Direction of the placement ray; the default points straight down.")]
        public Vector3 traceVector = Vector3.down;
        [Tooltip("Spawn only near the tagged points of the ambience player.")]
        public bool filterByPoints;
        [Tooltip("Tag of the points that sounds may spawn near.")]
        public string pointTag;
        [Min(0)] public int minPoints = 1;
        [Min(0f)] public float pointRadius = 5f;
    }
}

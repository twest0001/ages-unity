// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UI;

namespace Ages.AudioMod.Sample
{
    /// <summary>
    /// A 32 second drive that shows the audio modulation system: motor sound,
    /// ambience, an audio zone, a bus mix, generators and live analysis. Builds
    /// the whole scene itself, records picture and the Unity audio mix.
    /// </summary>
    [DefaultExecutionOrder(1000)]
    public sealed class AudioModDemo : MonoBehaviour
    {
        public const int Fps = 30, Width = 1920, Height = 1080;
        const float Seconds = 32f;
        const int WarmUp = 20;
        const float ZoneFrom = 66f, ZoneTo = 100f, BeaconX = 89f;

        public string frameFolder, wavPath;
        public bool Done { get; private set; }
        public int Failures { get; private set; }
        /// <summary>Called once while the "radio call" mix is held, for editor screenshots.</summary>
        public Action<AudioModDemo> MidRun;
        public AudioModWorld World { get; private set; }
        public MotorModel Model { get; private set; }

        readonly List<GameObject> _voiceMarkers = new List<GameObject>();

        ModulationBank _bank;
        ControlBus _music, _engineBus, _ambienceBus, _tone, _beacon, _beep;
        ModulationGenerator _envelope;
        BusMix _call;
        MotorSound _motor;
        AmbiencePlayer _ambience;
        WaveTablePlayer _radio;
        AudioAnalyzerTap _spectrum, _meter, _lkfs;
        Transform _car, _ears;
        readonly List<Transform> _wheels = new List<Transform>();
        Camera _camera;
        RenderTexture _target;
        Texture2D _pixels;
        Light _beaconLight;
        Material _beaconMaterial;
        AudioLowPassFilter _fountainFilter;
        AudioSource _fountain;

        Text _caption, _motorText, _zoneText, _mixText, _meterText;
        readonly Dictionary<string, (RectTransform fill, Text label)> _bars = new Dictionary<string, (RectTransform, Text)>();
        readonly List<RectTransform> _bands = new List<RectTransform>();
        RectTransform _rpmFill;

        BinaryWriter _wav;
        int _warm, _frame, _channels, _samples;
        bool _callOn, _callOff, _mid;
        float _x, _speed, _nextBeep, _peak;
        float _insideFor, _worstGain, _worstCutoff, _motorDucked = 9f, _motorAfter;
        int _occluded;
        int _maxGear, _maxVoices, _insideFrames, _outsideFrames;
        float _maxRpm, _minRpm = 9f, _minDuck = 9f, _musicAfter, _minZoneGain = 9f, _maxBeep, _minBeacon = 9f, _maxBeacon, _maxBand;

        void Start()
        {
            Application.runInBackground = true;
            Time.captureFramerate = Fps;
            Directory.CreateDirectory(frameFolder);
            BuildContent();
            BuildScene();
            BuildHud();
        }

        // ------------------------------------------------------------- content

        static T Asset<T>(string name) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            asset.name = name;
            return asset;
        }

        ControlBus Bus(string name, ModulationParameter p, float value, ModulationGenerator generator = null)
        {
            var bus = Asset<ControlBus>(name);
            bus.parameter = p;
            bus.defaultValue = value;
            if (generator != null) bus.generators.Add(generator);
            _bank.buses.Add(bus);
            return bus;
        }

        static AudioClip Clip(string name, float seconds, Func<float, float> wave)
        {
            int rate = 48000, n = (int)(seconds * rate);
            var data = new float[n];
            for (int i = 0; i < n; i++) data[i] = wave(i / (float)rate);
            var clip = AudioClip.Create(name, n, 1, rate, false);
            clip.SetData(data, 0);
            return clip;
        }

        static float Sin(float hz, float t) => Mathf.Sin(2f * Mathf.PI * hz * t);

        static float[] Noise(int n, float smooth, int seed)
        {
            var random = new System.Random(seed);
            var data = new float[n];
            float v = 0f;
            for (int i = 0; i < n; i++)
            {
                v += ((float)random.NextDouble() * 2f - 1f - v) * smooth;
                data[i] = v;
            }
            return data;
        }

        AmbiencePalette _palette;
        AudioClip _engineLow, _engineHigh, _musicClip, _hum, _water;

        void BuildContent()
        {
            _bank = Asset<ModulationBank>("demo.bank");
            var volume = Asset<ModulationParameter>("demo.volume");
            var lowPass = Asset<ModulationParameter>("demo.lowpass");
            lowPass.kind = ParameterKind.LowPassFrequency;
            lowPass.unitMin = 20f;
            lowPass.unitMax = 20000f;

            var lfo = Asset<ModulationGenerator>("demo.lfo");
            lfo.kind = GeneratorKind.Lfo;
            lfo.frequency = 0.8f;
            lfo.amplitude = 1f; // the sine is already 0..1
            lfo.offset = 0f;
            _envelope = Asset<ModulationGenerator>("demo.envelope");
            _envelope.kind = GeneratorKind.AdEnvelope;
            _envelope.loop = false;
            _envelope.attackTime = 0.03f;
            _envelope.decayTime = 0.4f;
            _bank.generators.Add(lfo);
            _bank.generators.Add(_envelope);

            _music = Bus("music", volume, 0.8f);
            _engineBus = Bus("engine", volume, 1f);
            _ambienceBus = Bus("ambience", volume, 1f);
            _tone = Bus("music low-pass", lowPass, 1f);
            _beacon = Bus("beacon (LFO)", volume, 1f, lfo);
            _beep = Bus("radio beep (envelope)", volume, 1f, _envelope);

            _call = Asset<BusMix>("radio call");
            _call.stages.Add(new MixStage { bus = _music, value = 0.15f, attackTime = 1f, releaseTime = 1.5f });
            _call.stages.Add(new MixStage { bus = _engineBus, value = 0.3f, attackTime = 1f, releaseTime = 1.5f });
            _call.stages.Add(new MixStage { bus = _ambienceBus, value = 0.15f, attackTime = 1f, releaseTime = 1.5f });
            _call.stages.Add(new MixStage { bus = _tone, value = 0.55f, attackTime = 1f, releaseTime = 1.5f });
            _bank.mixes.Add(_call);

            // Synthesised sounds: nothing is imported.
            AudioClip Engine(string name, float hz, int seed)
            {
                var noise = Noise(48000, 0.15f, seed);
                return Clip(name, 1f, t =>
                {
                    float pulse = 0.6f + 0.4f * Sin(hz / 2f, t);
                    float s = Sin(hz, t) + 0.6f * Sin(hz * 2, t) + 0.35f * Sin(hz * 3, t) + 0.2f * Sin(hz * 5, t);
                    return 0.16f * pulse * s + 0.1f * noise[Mathf.Min(47999, (int)(t * 48000))];
                });
            }
            _engineLow = Engine("engine low", 56f, 3);
            _engineHigh = Engine("engine high", 112f, 4);

            float[] notes = { 261.63f, 329.63f, 392f, 523.25f, 440f, 392f, 329.63f, 293.66f };
            _musicClip = Clip("music", 4f, t =>
            {
                int k = (int)(t * 4f) % 16;
                float hz = notes[k % 8] * (k >= 8 ? 1.122f : 1f), local = t * 4f % 1f;
                float env = Mathf.Min(1f, local * 30f) * Mathf.Exp(-local * 3f);
                // saw-like, so the low-pass is audible
                float s = Sin(hz, t) + 0.5f * Sin(2 * hz, t) + 0.33f * Sin(3 * hz, t) + 0.25f * Sin(4 * hz, t) + 0.2f * Sin(5 * hz, t) + 0.14f * Sin(7 * hz, t);
                return 0.22f * env * s;
            });
            _hum = Clip("beacon hum", 1f, t => 0.3f * (Sin(330f, t) + 0.5f * Sin(495f, t)));
            var water = Noise(96000, 0.55f, 11);
            _water = Clip("fountain", 2f, t => 0.7f * water[Mathf.Min(95999, (int)(t * 48000))]);

            var chirp = Clip("bird", 1.35f, t =>
            {
                if (t % 0.45f > 0.3f) return 0f;
                float local = t % 0.45f % 0.15f / 0.15f;
                float hz = 2600f + 1400f * local;
                return 0.45f * Mathf.Sin(Mathf.PI * local) * Sin(hz, t);
            });
            var gust = Noise(192000, 0.03f, 7);
            var wind = Clip("wind", 4f, t => (0.8f + 0.5f * Sin(0.25f, t)) * gust[Mathf.Min(191999, (int)(t * 48000))]);

            var birds = Asset<AmbienceLayer>("birds");
            birds.clip = chirp;
            birds.maxVoices = 4;
            birds.volume = 0.5f;
            birds.randomPitch = true;
            birds.pitchRange = new Vector2(0.75f, 1.35f);
            birds.fadeIn = birds.fadeOut = new Vector2(0.05f, 0.1f);
            birds.spawnDelay = new Vector2(0.1f, 0.7f);
            birds.distance = new Vector2(5f, 11f);
            birds.angle = new Vector2(15f, 75f);
            birds.height = new Vector2(1.5f, 3.5f);
            birds.cullByDistance = false;
            var air = Asset<AmbienceLayer>("wind");
            air.clip = wind;
            air.loopClip = true;
            air.volume = 0.45f;
            air.distance = new Vector2(2f, 3f);
            air.cullByDistance = false;
            _palette = Asset<AmbiencePalette>("countryside");
            _palette.entries.Add(new PaletteEntry { layer = birds });
            _palette.entries.Add(new PaletteEntry { layer = air });
            _bank.palettes.Add(_palette);

            Model = Asset<MotorModel>("demo motor");
            var rpm = new MotorModel.Part { kind = MotorComponentKind.RpmCurve, parameters = new[] { 9f } };
            float[] tops = { 25f, 45f, 65f, 100f };
            for (int g = 0; g < tops.Length; g++)
                rpm.gears.Add(new MotorModel.Gear
                {
                    ratio = 1f, speedTopKmh = tops[g],
                    rpm = AnimationCurve.Linear(0f, g == 0 ? 0.18f : 0.45f, 1f, 0.92f),
                });
            Model.parts.Add(new MotorModel.Part { kind = MotorComponentKind.ThrottleState, parameters = new[] { 1f } });
            Model.parts.Add(rpm);
        }

        // --------------------------------------------------------------- scene

        static Material Paint(Color color, float smooth = 0.2f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { color = color };
            m.SetFloat("_Smoothness", smooth);
            return m;
        }

        Transform Shape(PrimitiveType type, string name, Vector3 at, Vector3 scale, Material material, Transform parent = null)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Destroy(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = at;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go.transform;
        }

        Transform Box(Vector3 at, Vector3 size, Material m, Transform parent = null) => Shape(PrimitiveType.Cube, "box", at, size, m, parent);

        AudioSource Source(string name, AudioClip clip, Vector3 at, float volume, float spatial)
        {
            var go = new GameObject(name);
            go.transform.position = at;
            var s = go.AddComponent<AudioSource>();
            s.clip = clip;
            s.loop = true;
            s.volume = volume;
            s.spatialBlend = spatial;
            s.dopplerLevel = 0f;
            s.rolloffMode = AudioRolloffMode.Linear;
            s.minDistance = 4f;
            s.maxDistance = 45f;
            return s;
        }

        void BuildScene()
        {
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.5f, 0.6f);
            var sun = new GameObject("sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.5f;
            sun.color = new Color(1f, 0.95f, 0.85f);
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42f, 28f, 0f);

            var grass = Paint(new Color(0.24f, 0.42f, 0.2f), 0f);
            var asphalt = Paint(new Color(0.16f, 0.16f, 0.17f));
            var white = Paint(new Color(0.85f, 0.85f, 0.82f));
            var concrete = Paint(new Color(0.55f, 0.53f, 0.5f));
            var trunk = Paint(new Color(0.35f, 0.23f, 0.14f), 0f);
            var leaves = Paint(new Color(0.16f, 0.35f, 0.15f), 0f);
            var yellow = Paint(new Color(1f, 0.75f, 0.05f), 0.4f);

            Box(new Vector3(75f, -0.55f, 20f), new Vector3(260f, 1f, 90f), grass);
            Box(new Vector3(75f, -0.04f, 0f), new Vector3(260f, 0.1f, 6f), asphalt);
            for (float x = -30f; x < 180f; x += 4f) Box(new Vector3(x, 0.015f, 0f), new Vector3(2f, 0.02f, 0.16f), white);
            var random = new System.Random(5);
            for (float x = -25f; x < 175f; x += 4.5f)
            {
                if (x > ZoneFrom - 4f && x < ZoneTo + 4f) continue;
                float z = 7f + (float)random.NextDouble() * 12f, h = 1f + (float)random.NextDouble();
                Shape(PrimitiveType.Cylinder, "trunk", new Vector3(x, h * 0.6f, z), new Vector3(0.4f, h * 0.6f, 0.4f), trunk);
                Shape(PrimitiveType.Sphere, "crown", new Vector3(x, h * 1.2f + 1f, z), new Vector3(2.4f, 2.8f, 2.4f), leaves);
            }

            // The tunnel: back wall, posts and roof, open to the camera.
            float mid = (ZoneFrom + ZoneTo) * 0.5f, length = ZoneTo - ZoneFrom;
            Box(new Vector3(mid, 2.6f, 4f), new Vector3(length, 5.2f, 0.6f), concrete);
            Box(new Vector3(mid, 5.4f, 0.4f), new Vector3(length, 0.4f, 7.8f), concrete);
            foreach (float x in new[] { ZoneFrom, ZoneTo })
                Box(new Vector3(x, 2.6f, -3.3f), new Vector3(0.4f, 5.2f, 0.4f), concrete);
            var lamp = Paint(new Color(1f, 0.85f, 0.55f));
            lamp.EnableKeyword("_EMISSION");
            lamp.SetColor("_EmissionColor", new Color(0.9f, 0.65f, 0.3f));
            for (float x = ZoneFrom + 3f; x < ZoneTo; x += 5f) Box(new Vector3(x, 3.6f, 3.65f), new Vector3(1.6f, 0.25f, 0.1f), lamp);
            // Zone outline.
            foreach (float y in new[] { 0.06f, 5.7f })
                Box(new Vector3(mid, y, -3.6f), new Vector3(length, 0.1f, 0.1f), yellow);
            foreach (float x in new[] { ZoneFrom, ZoneTo })
                Box(new Vector3(x, 2.88f, -3.6f), new Vector3(0.1f, 5.64f, 0.1f), yellow);

            _beaconMaterial = Paint(new Color(1f, 0.35f, 0.1f), 0.6f);
            _beaconMaterial.EnableKeyword("_EMISSION");
            Shape(PrimitiveType.Sphere, "beacon", new Vector3(BeaconX, 6.2f, -3.3f), Vector3.one * 0.9f, _beaconMaterial);
            _beaconLight = new GameObject("beacon light").AddComponent<Light>();
            _beaconLight.type = LightType.Point;
            _beaconLight.color = new Color(1f, 0.45f, 0.1f);
            _beaconLight.range = 12f;
            _beaconLight.transform.position = new Vector3(BeaconX, 6.3f, -4.2f);

            // A fountain outside, past the tunnel mouth.
            var water = Paint(new Color(0.35f, 0.65f, 0.95f), 0.8f);
            Shape(PrimitiveType.Cylinder, "basin", new Vector3(58f, 0.25f, 6f), new Vector3(3f, 0.25f, 3f), concrete);
            Shape(PrimitiveType.Cylinder, "jet", new Vector3(58f, 1.4f, 6f), new Vector3(0.4f, 1.1f, 0.4f), water);

            // The car.
            _car = new GameObject("car").transform;
            var red = Paint(new Color(0.75f, 0.08f, 0.06f), 0.75f);
            var glass = Paint(new Color(0.1f, 0.14f, 0.2f), 0.9f);
            var tyre = Paint(new Color(0.05f, 0.05f, 0.05f), 0.1f);
            Box(new Vector3(0f, 0.75f, 0f), new Vector3(4.2f, 0.7f, 1.9f), red, _car);
            Box(new Vector3(-0.3f, 1.37f, 0f), new Vector3(2.2f, 0.6f, 1.7f), glass, _car);
            Box(new Vector3(-0.3f, 1.72f, 0f), new Vector3(1.9f, 0.12f, 1.75f), red, _car);
            foreach (float x in new[] { -1.4f, 1.4f })
                foreach (float z in new[] { -0.95f, 0.95f })
                {
                    var hub = new GameObject("wheel").transform;
                    hub.SetParent(_car, false);
                    hub.localPosition = new Vector3(x, 0.45f, z);
                    var disc = Shape(PrimitiveType.Cylinder, "tyre", Vector3.zero, new Vector3(0.9f, 0.16f, 0.9f), tyre, hub);
                    disc.localRotation = Quaternion.Euler(90f, 0f, 0f);
                    Box(Vector3.zero, new Vector3(0.6f, 0.09f, 0.34f), white, hub);
                    _wheels.Add(hub);
                }

            _ears = new GameObject("listener").transform;
            _ears.gameObject.AddComponent<AudioListener>();
            _spectrum = Tap(AnalyzerKind.Spectrum, 1, 40);
            _meter = Tap(AnalyzerKind.Meter, 1, 0);
            _lkfs = Tap(AnalyzerKind.Lkfs, 0, 0);

            var worldObject = new GameObject("audio world");
            worldObject.SetActive(false);
            World = worldObject.AddComponent<AudioModWorld>();
            World.bank = _bank;
            World.listener = _ears;
            _ambience = worldObject.AddComponent<AmbiencePlayer>();
            _ambience.startPalettes.Add(_palette);
            _ambience.spatialBlend = 0.7f;
            worldObject.SetActive(true);

            var zoneObject = new GameObject("tunnel zone");
            zoneObject.transform.position = new Vector3(mid, 2.8f, 0f);
            zoneObject.SetActive(false);
            var zone = zoneObject.AddComponent<AudioZone>();
            zone.halfExtents = new Vector3(length * 0.5f, 3f, 5f);
            zone.exteriorVolume = 0.25f;
            zone.exteriorTime = 0.8f;
            zone.exteriorLowPass = 700f;
            zone.exteriorLowPassTime = 0.8f;
            zoneObject.SetActive(true);

            _fountain = Source("fountain", _water, new Vector3(58f, 1f, 6f), 0.6f, 1f);
            _fountain.maxDistance = 60f;
            _fountainFilter = _fountain.gameObject.AddComponent<AudioLowPassFilter>();
            var affected = _fountain.gameObject.AddComponent<ZoneAffectedSource>();
            affected.lowPass = _fountainFilter;
            affected.baseVolume = 0.6f;
            _fountain.Play();

            var motorObject = new GameObject("motor sound");
            motorObject.SetActive(false);
            _motor = motorObject.AddComponent<MotorSound>();
            _motor.model = Model;
            var low = Source("engine low loop", _engineLow, Vector3.zero, 0f, 0f);
            var high = Source("engine high loop", _engineHigh, Vector3.zero, 0f, 0f);
            _motor.loops = new[]
            {
                new MotorSound.Loop { source = low, volumeByRpm = AnimationCurve.Linear(0f, 0.8f, 1f, 0.25f), pitchByRpm = AnimationCurve.Linear(0f, 0.7f, 1f, 2.1f) },
                new MotorSound.Loop { source = high, volumeByRpm = AnimationCurve.Linear(0f, 0f, 1f, 0.8f), pitchByRpm = AnimationCurve.Linear(0f, 0.6f, 1f, 1.5f) },
            };
            _motor.volumeModulation = _engineBus;
            motorObject.SetActive(true);

            var music = Source("music", _musicClip, Vector3.zero, 0.5f, 0f);
            var musicFilter = music.gameObject.AddComponent<AudioLowPassFilter>();
            Destination(music.gameObject, _music, DestinationTarget.Volume, music, 0.55f);
            var tone = Destination(music.gameObject, _tone, DestinationTarget.LowPassCutoff, music, 1f);
            tone.lowPass = musicFilter;
            music.Play();

            var hum = Source("beacon hum", _hum, new Vector3(BeaconX, 6f, -3f), 0f, 1f);
            hum.minDistance = 3f;
            hum.maxDistance = 22f;
            Destination(hum.gameObject, _beacon, DestinationTarget.Volume, hum, 0.35f);
            hum.Play();

            var radio = new GameObject("radio");
            radio.SetActive(false);
            var radioSource = radio.AddComponent<AudioSource>();
            radioSource.spatialBlend = 0f;
            _radio = radio.AddComponent<WaveTablePlayer>();
            _radio.table = Asset<WaveTableAsset>("radio tone");
            _radio.frequency = 880f;
            _radio.amplitude = 0f;
            radioSource.clip = Clip("silence", 1f, t => 0f); // the player writes over it
            radioSource.loop = true;
            radio.SetActive(true);
            radioSource.Play();

            _camera = new GameObject("camera").AddComponent<Camera>();
            _camera.fieldOfView = 40f;
            _camera.nearClipPlane = 0.3f;
            _camera.farClipPlane = 250f;
            _camera.clearFlags = CameraClearFlags.SolidColor;
            _camera.backgroundColor = new Color(0.52f, 0.7f, 0.88f);
            var data = _camera.gameObject.AddComponent<UniversalAdditionalCameraData>();
            data.renderPostProcessing = true;
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            _camera.targetTexture = _target;
            Place(0f);
        }

        AudioAnalyzerTap Tap(AnalyzerKind kind, int mode, int bands)
        {
            _ears.gameObject.SetActive(false);
            var tap = _ears.gameObject.AddComponent<AudioAnalyzerTap>();
            tap.kind = kind;
            tap.mode = mode;
            tap.bands = bands;
            tap.attackMs = 30f;
            tap.releaseMs = 200f;
            _ears.gameObject.SetActive(true);
            return tap;
        }

        ModulationDestination Destination(GameObject go, ScriptableObject value, DestinationTarget target, AudioSource source, float baseValue)
        {
            var d = go.AddComponent<ModulationDestination>();
            d.world = World;
            d.value = value;
            d.target = target;
            d.source = source;
            d.baseValue = baseValue;
            return d;
        }

        // ----------------------------------------------------------------- HUD

        Font _font;
        RectTransform _hud;

        RectTransform Panel(float x, float y, float w, float h, Color color, RectTransform parent = null)
        {
            var go = new GameObject("panel", typeof(RectTransform), typeof(Image));
            var r = (RectTransform)go.transform;
            r.SetParent(parent != null ? parent : _hud, false);
            r.anchorMin = r.anchorMax = r.pivot = new Vector2(0f, 1f);
            r.anchoredPosition = new Vector2(x, -y);
            r.sizeDelta = new Vector2(w, h);
            go.GetComponent<Image>().color = color;
            return r;
        }

        Text Label(float x, float y, float w, float h, int size, string text = "")
        {
            var go = new GameObject("text", typeof(RectTransform), typeof(Text));
            var r = (RectTransform)go.transform;
            r.SetParent(_hud, false);
            r.anchorMin = r.anchorMax = r.pivot = new Vector2(0f, 1f);
            r.anchoredPosition = new Vector2(x, -y);
            r.sizeDelta = new Vector2(w, h);
            var t = go.GetComponent<Text>();
            t.font = _font;
            t.fontSize = size;
            t.color = Color.white;
            t.text = text;
            t.horizontalOverflow = HorizontalWrapMode.Overflow;
            t.verticalOverflow = VerticalWrapMode.Overflow;
            return t;
        }

        static readonly Color Back = new Color(0.03f, 0.035f, 0.05f, 0.95f), Fill = new Color(0.25f, 0.8f, 1f), Trough = new Color(1f, 1f, 1f, 0.12f);

        void BuildHud()
        {
            _font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            var go = new GameObject("hud", typeof(Canvas));
            var canvas = go.GetComponent<Canvas>();
            canvas.renderMode = RenderMode.WorldSpace;
            canvas.worldCamera = _camera;
            _hud = (RectTransform)go.transform;
            _hud.SetParent(_camera.transform, false);
            _hud.sizeDelta = new Vector2(Width, Height);
            _hud.localPosition = new Vector3(0f, 0f, 0.5f);
            _hud.localScale = Vector3.one * (2f * 0.5f * Mathf.Tan(20f * Mathf.Deg2Rad) / Height);

            Panel(0, 0, Width, 86, Back);
            _caption = Label(32, 20, 1850, 50, 38);

            Panel(24, 106, 470, 190, Back);
            _motorText = Label(44, 118, 440, 120, 28);
            _rpmFill = Panel(0, 0, 0, 26, new Color(1f, 0.55f, 0.15f), Panel(44, 252, 430, 26, Trough));

            Panel(1366, 106, 530, 440, Back);
            Label(1386, 116, 500, 34, 28, "CONTROL BUSES");
            float y = 158;
            foreach (var name in new[] { "music", "engine", "ambience", "music low-pass", "beacon (LFO)", "radio beep (envelope)" })
            {
                var label = Label(1386, y, 500, 26, 22, name);
                var trough = Panel(1386, y + 30, 490, 18, Trough);
                _bars[name] = (Panel(0, 0, 0, 18, Fill, trough), label);
                y += 63;
            }

            Panel(24, 316, 470, 150, Back);
            _zoneText = Label(44, 328, 440, 130, 26);
            Panel(24, 486, 470, 96, Back);
            _mixText = Label(44, 498, 440, 80, 26);

            Panel(1366, 780, 530, 276, Back);
            Label(1386, 790, 500, 30, 24, "FINAL MIX: mel spectrum");
            for (int i = 0; i < 40; i++)
            {
                var bar = Panel(1386 + i * 12.3f, 960, 9f, 4f, Fill);
                bar.pivot = new Vector2(0f, 0f);
                _bands.Add(bar);
            }
            _meterText = Label(1386, 975, 500, 70, 23);
        }

        // ---------------------------------------------------------------- tour

        static float Ramp(float t, params float[] keys)
        {
            // pairs of (time, value), linear with a soft step between them
            if (t <= keys[0]) return keys[1];
            for (int i = 2; i < keys.Length; i += 2)
                if (t < keys[i]) return Mathf.Lerp(keys[i - 1], keys[i + 1], (t - keys[i - 2]) / (keys[i] - keys[i - 2]));
            return keys[keys.Length - 1];
        }

        void Place(float t)
        {
            _car.position = new Vector3(_x, 0f, 0f);
            _ears.position = _car.position + new Vector3(0f, 1.5f, 0f);
            _camera.transform.position = new Vector3(_x + 1.5f, 5.2f, -19f);
            _camera.transform.rotation = Quaternion.Euler(8f, 0f, 0f);
        }

        void Update()
        {
            if (Done || _car == null) return;
            float t = _warm < WarmUp ? 0f : _frame / (float)Fps;
            // km/h: idle, accelerate, slow in the tunnel, wait for the call, drive out
            float kmh = Ramp(t, 0f, 0f, 3.5f, 0f, 9.5f, 45f, 12f, 45f, 15f, 0f, 23.5f, 0f, 29f, 70f, 32f, 70f);
            float speed = kmh / 3.6f;
            _motor.throttle = speed > _speed + 0.01f ? 1f : 0f;
            _motor.speed = speed;
            _motor.brake = speed < _speed - 0.01f ? 1f : 0f;
            _speed = speed;
            if (_warm >= WarmUp) _x += speed / Fps;
            Place(t);
            foreach (var w in _wheels) w.localRotation = Quaternion.Euler(0f, 0f, -_x / 0.45f * Mathf.Rad2Deg);

            // The call starts once the car is waiting in the tunnel.
            if (!_callOn && t >= 18f) { World.ActivateMix(_call); _callOn = true; _nextBeep = 18.4f; }
            if (!_callOff && t >= 22.5f) { World.DeactivateMix(_call); _callOff = true; }
            if (_callOn && !_callOff && t >= _nextBeep) { World.Retrigger(_envelope); _nextBeep += 0.7f; }
        }

        float Value(ControlBus bus, out float unit)
        {
            unit = 0f;
            if (!World.TryRead(bus, out var v)) return 0f;
            unit = v.unit;
            return v.normalized;
        }

        void LateUpdate()
        {
            if (Done || _car == null) return;
            float t = _warm < WarmUp ? 0f : _frame / (float)Fps;
            var zone = World.ListenerState;
            bool inside = zone.inside_count > 0;

            float ambience = Value(_ambienceBus, out _), beacon = Value(_beacon, out _);
            bool calling = _callOn && !_callOff;
            // Before the first retrigger the envelope has already run once; only use it during the call.
            float beep = Value(_beep, out _);
            _radio.amplitude = calling ? 0.3f * beep : 0f;

            // Half a second after the zone's fade: what an outside ambience voice must sound like.
            _insideFor = inside ? _insideFor + 1f / Fps : 0f;
            int voices = 0;
            foreach (var source in _ambience.GetComponentsInChildren<AudioSource>())
            {
                if (!source.isActiveAndEnabled) continue;
                var affected = source.GetComponent<ZoneAffectedSource>();
                if (_insideFor > 1.3f && affected.baseVolume > 0.01f && !InZone(source.transform.position))
                {
                    _occluded++;
                    _worstGain = Mathf.Max(_worstGain, source.volume / affected.baseVolume);
                    _worstCutoff = Mathf.Max(_worstCutoff, source.GetComponent<AudioLowPassFilter>().cutoffFrequency);
                }
                source.volume *= ambience; // the player has no bus input of its own
                if (source.loop) continue;
                voices++;
                if (voices > _voiceMarkers.Count)
                {
                    var m = Paint(new Color(0.2f, 0.9f, 1f));
                    m.EnableKeyword("_EMISSION");
                    m.SetColor("_EmissionColor", new Color(0.1f, 0.6f, 0.8f));
                    _voiceMarkers.Add(Shape(PrimitiveType.Sphere, "voice", Vector3.zero, Vector3.one * 0.7f, m).gameObject);
                }
                var marker = _voiceMarkers[voices - 1];
                marker.SetActive(true);
                marker.transform.position = source.transform.position;
            }
            for (int i = voices; i < _voiceMarkers.Count; i++) _voiceMarkers[i].SetActive(false);

            _beaconLight.intensity = 14f * beacon;
            _beaconMaterial.SetColor("_EmissionColor", new Color(1f, 0.4f, 0.08f) * (3f * beacon));

            var output = _motor.Output;
            var low = _motor.loops[0];
            float unducked = low.volumeByRpm.Evaluate(output.rpm) * output.volume;
            float motorLevel = unducked > 0.01f ? low.source.volume / unducked : 1f;
            _caption.text = t < 3.5f ? "AGES audio modulation: engine idle (motor simulation) + countryside ambience + music"
                : t < 11.5f ? "Motor simulation: RPM and gear follow speed and drive the pitch of two engine loops"
                : t < 18f ? "Audio zone (tunnel): outside sounds get quieter and low-passed as the listener enters"
                : t < 22.5f ? "Bus mix \"radio call\": music, engine and ambience duck; beeps come from an envelope generator"
                : t < 26f ? "Mix released: every bus fades back to its own value"
                : "Out of the tunnel: the outside world opens up again";
            _motorText.text = $"MOTOR SIM\nspeed {_speed * 3.6f,3:0} km/h    gear {output.gear + 1}\nRPM {output.rpm,4:0.00} (1 = red line)";
            _rpmFill.sizeDelta = new Vector2(430f * Mathf.Clamp01(output.rpm), 26f);
            _zoneText.text = inside
                ? $"LISTENER: INSIDE ZONE\noutside sounds: volume {zone.exterior_volume:0.00}\nlow-pass {zone.exterior_lpf:0} Hz"
                : "LISTENER: outside zones\noutside sounds: volume 1.00\nlow-pass off";
            _zoneText.color = inside ? new Color(1f, 0.85f, 0.2f) : Color.white;
            _mixText.text = $"MIX \"radio call\": {(calling ? "ACTIVE" : "off")}\nambience voices playing: {voices}";
            _mixText.color = calling ? new Color(1f, 0.55f, 0.4f) : Color.white;
            foreach (var bus in new[] { _music, _engineBus, _ambienceBus, _tone, _beacon, _beep })
            {
                float value = Value(bus, out float unit);
                if (bus == _beep && !calling) value = 0f;
                var bar = _bars[bus.name];
                bar.fill.sizeDelta = new Vector2(490f * Mathf.Clamp01(value), 18f);
                bar.label.text = bus == _tone ? $"{bus.name}   {value:0.00}  ({unit:0} Hz)" : $"{bus.name}   {value:0.00}";
            }

            var spectrum = _spectrum.Values;
            float band = 0f;
            for (int i = 0; i < _bands.Count; i++)
            {
                float v = i < (int)_spectrum.Info.rows && i < spectrum.Length ? spectrum[i] : 0f; // one row per band
                float db = 10f * Mathf.Log10(Mathf.Max(v, 1e-9f));
                float h = Mathf.Clamp01((db + 60f) / 70f);
                band = Mathf.Max(band, v);
                _bands[i].sizeDelta = new Vector2(9f, 4f + 130f * h);
            }
            var meter = _meter.Values;
            var info = _meter.Info;
            float rms = info.rows > 0 ? meter[(info.rows - 1) * info.stride] : 0f;
            var lk = _lkfs.Values;
            float momentary = _lkfs.Info.rows > 0 ? lk[1] : -70f;
            _meterText.text = $"RMS {20f * Mathf.Log10(Mathf.Max(rms, 1e-5f)):0.0} dB\nloudness (momentary) {momentary:0.0} LKFS";

            Canvas.ForceUpdateCanvases();
            var request = new RenderPipeline.StandardRequest { destination = _target };
            RenderPipeline.SubmitRenderRequest(_camera, request);

            if (_warm < WarmUp)
            {
                if (++_warm == WarmUp) StartRecording();
                return;
            }
            Record(t);

            // Checks over the run.
            _maxGear = Mathf.Max(_maxGear, output.gear);
            _maxRpm = Mathf.Max(_maxRpm, output.rpm);
            if (t > 1f) _minRpm = Mathf.Min(_minRpm, output.rpm);
            _maxVoices = Mathf.Max(_maxVoices, voices);
            if (inside) { _insideFrames++; _minZoneGain = Mathf.Min(_minZoneGain, _fountain.volume / 0.6f); }
            else _outsideFrames++;
            float musicNow = Value(_music, out _);
            if (calling) { _minDuck = Mathf.Min(_minDuck, musicNow); _maxBeep = Mathf.Max(_maxBeep, beep); }
            if (t > 25f) _musicAfter = musicNow;
            _minBeacon = Mathf.Min(_minBeacon, beacon);
            _maxBeacon = Mathf.Max(_maxBeacon, beacon);
            _maxBand = Mathf.Max(_maxBand, band);
            if (calling) _motorDucked = Mathf.Min(_motorDucked, motorLevel);
            if (t > 25f) _motorAfter = motorLevel;

            if (!_mid && t >= 20f) { _mid = true; MidRun?.Invoke(this); }
            if (++_frame >= (int)(Seconds * Fps)) Finish();
        }

        // ------------------------------------------------------------ recording

        void StartRecording()
        {
            _channels = AudioSettings.speakerMode == AudioSpeakerMode.Mono ? 1 : 2;
            _wav = new BinaryWriter(File.Create(wavPath));
            _wav.Write(new byte[44]);
            if (!AudioRenderer.Start()) throw new InvalidOperationException("AudioRenderer did not start");
        }

        void Record(float t)
        {
            using (var buffer = new NativeArray<float>(AudioRenderer.GetSampleCountForCaptureFrame() * _channels, Allocator.TempJob))
            {
                AudioRenderer.Render(buffer);
                for (int i = 0; i < buffer.Length; i++)
                {
                    _peak = Mathf.Max(_peak, Mathf.Abs(buffer[i]));
                    _wav.Write((short)(Mathf.Clamp(buffer[i], -1f, 1f) * 32767f));
                }
                _samples += buffer.Length;
            }
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
            File.WriteAllBytes(Path.Combine(frameFolder, $"frame_{_frame:D5}.png"), _pixels.EncodeToPNG());
        }

        static bool InZone(Vector3 p) // the box of the tunnel zone
            => p.x >= ZoneFrom && p.x <= ZoneTo && Mathf.Abs(p.y - 2.8f) <= 3f && Mathf.Abs(p.z) <= 5f;

        void Check(string name, bool ok, string detail)
        {
            if (!ok) Failures++;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} audiomod play {name} | {detail}");
        }

        void Finish()
        {
            AudioRenderer.Stop();
            int rate = AudioSettings.outputSampleRate, bytes = _samples * 2;
            _wav.Seek(0, SeekOrigin.Begin);
            _wav.Write("RIFF".ToCharArray()); _wav.Write(36 + bytes); _wav.Write("WAVEfmt ".ToCharArray());
            _wav.Write(16); _wav.Write((short)1); _wav.Write((short)_channels); _wav.Write(rate);
            _wav.Write(rate * _channels * 2); _wav.Write((short)(_channels * 2)); _wav.Write((short)16);
            _wav.Write("data".ToCharArray()); _wav.Write(bytes);
            _wav.Dispose();

            Check("motor", _maxGear >= 2 && _maxRpm > 0.7f && _minRpm < 0.3f, $"top gear {_maxGear + 1}, rpm {_minRpm:0.00}..{_maxRpm:0.00}");
            Check("ambience", _maxVoices >= 2, $"up to {_maxVoices} one-shot voices at once");
            Check("zone", _insideFrames > 100 && _outsideFrames > 100 && _minZoneGain < 0.35f,
                  $"{_insideFrames} frames inside, outside-source gain down to {_minZoneGain:0.00}");
            Check("mix fade", _minDuck < 0.2f && _musicAfter > 0.75f, $"music bus down to {_minDuck:0.00}, back to {_musicAfter:0.00}");
            Check("ambience in zone", _occluded > 30 && _worstGain < 0.27f && _worstCutoff < 750f,
                  $"{_occluded} outside voice frames heard from inside: highest gain {_worstGain:0.00}, highest low-pass {_worstCutoff:0} Hz");
            Check("motor bus", Mathf.Abs(_motorDucked - 0.3f) < 0.02f && Mathf.Abs(_motorAfter - 1f) < 0.02f,
                  $"loop volume x{_motorDucked:0.00} during the mix, x{_motorAfter:0.00} after");
            Check("generators", _maxBeep > 0.5f && _maxBeacon - _minBeacon > 0.7f, $"envelope peak {_maxBeep:0.00}, LFO {_minBeacon:0.00}..{_maxBeacon:0.00}");
            Check("analysis", _maxBand > 0f && _lkfs.Info.rows > 0, $"largest band {_maxBand:g3}, lkfs rows {_lkfs.Info.rows}");
            Check("audio", _peak > 0.05f && _peak < 0.999f, $"peak {_peak:0.000}, {_samples / _channels / (float)rate:0.0} s at {rate} Hz");
            Done = true;
        }
    }
}

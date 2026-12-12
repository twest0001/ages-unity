// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// One batch run (no -quit): package validator, .mid import, offline demo (stills,
// video frames, audio) and a play-mode check of AgesMusicPlayer.
//   -executeMethod Ages.Music.Demo.MusicDemoRun.Run
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using Ages.Music.Tests;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Music.Demo
{
    public static unsafe class MusicDemoRun
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 30, Rate = 48000, PerFrame = Rate / Fps;
        const int BarTicks = 3840, StepTicks = 240, SongBars = 16;
        const string Folder = "Assets/AgesMusicDemo/";
        static readonly string[] SectionNames = { "INTRO", "VERSE", "CHORUS", "BREAK" };
        static readonly Color[] SectionColors =
        {
            new Color(0.2f, 0.45f, 0.9f), new Color(0.15f, 0.7f, 0.4f), new Color(0.95f, 0.45f, 0.1f), new Color(0.6f, 0.25f, 0.8f),
        };
        static int _failures;

        static void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS {name} | {detail}");
            else
            {
                _failures++;
                Debug.LogError($"AGES-FAIL {name} | {detail}");
            }
        }

        public static void Run()
        {
            var oldDefault = GraphicsSettings.defaultRenderPipeline;
            var oldQuality = QualitySettings.renderPipeline;
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Check("music.bindings", ValidateBindings.Check() == 0, "see the line above");
                Check("music.playback", ValidatePlayback.Check() == 0, "see the line above");
                Check("music.editor_audit", Ages.EditorKit.AgesEditorAudit.Print("com.twest.ages.music"), "editor audit");
                Record(ImportSong());
            }
            catch (Exception e)
            {
                Check("music.demo", false, e.ToString());
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = oldDefault;
                QualitySettings.renderPipeline = oldQuality;
            }
            try { PlayModeCheck(); }
            catch (Exception e)
            {
                Check("music.playmode", false, e.ToString());
                Finish();
            }
        }

        /// <summary>
        /// The editor tools run: package validator and editor checks, the demo assets and scene,
        /// the play-mode check, then the window screenshots (which end the editor).
        ///   -executeMethod Ages.Music.Demo.MusicDemoRun.GuiRun
        /// </summary>
        public static void GuiRun()
        {
            try
            {
                ShaderUtil.allowAsyncCompilation = false;
                Check("music.bindings", ValidateBindings.Check() == 0, "see the line above");
                Check("music.playback", ValidatePlayback.Check() == 0, "see the line above");
                Check("music.editor_tools", ValidateEditor.Check() == 0, "see the lines above");
                Check("music.editor_audit", Ages.EditorKit.AgesEditorAudit.Print("com.twest.ages.music"), "editor audit");
                var song = ImportSong();
                BuildEditorDemo(song);
            }
            catch (Exception e) { Check("music.gui_setup", false, e.ToString()); }
            PlayModeCheck(() =>
            {
                Debug.Log($"AGES-INFO music run before the screenshots: {_failures} failures");
                EditorApplication.isPlaying = false;
                void Wait()
                {
                    if (EditorApplication.isPlaying) return;
                    EditorApplication.update -= Wait;
                    EditorSceneManager.OpenScene(Folder + "MusicEditorDemo.unity");
                    Ages.EditorKit.AgesWindowCapture.CaptureDocs();
                }
                EditorApplication.update += Wait;
            });
        }

        static void WriteWavMono(string path, float[] samples)
        {
            using var w = new BinaryWriter(File.Create(path));
            int bytes = samples.Length * 2;
            w.Write(Encoding.ASCII.GetBytes("RIFF"));
            w.Write(36 + bytes);
            w.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
            w.Write(16);
            w.Write((short)1);
            w.Write((short)1);
            w.Write(Rate);
            w.Write(Rate * 2);
            w.Write((short)2);
            w.Write((short)16);
            w.Write(Encoding.ASCII.GetBytes("data"));
            w.Write(bytes);
            foreach (var v in samples) w.Write((short)(Mathf.Clamp(v, -1, 1) * 32767));
        }

        // Real assets for the editor windows: clips as WAV files, instruments, patterns and a scene with a player.
        static void BuildEditorDemo(AgesSong song)
        {
            Directory.CreateDirectory(Folder + "Audio");
            Instruments(out var drums, out var bass, out var lead);
            var clips = new Dictionary<AudioClip, AudioClip>();
            AgesInstrument Persist(AgesInstrument source, string name)
            {
                var asset = ScriptableObject.CreateInstance<AgesInstrument>();
                asset.volumeDb = source.volumeDb;
                asset.attack = source.attack;
                asset.decay = source.decay;
                asset.sustain = source.sustain;
                asset.release = source.release;
                asset.zones = source.zones.Select(z =>
                {
                    if (!clips.TryGetValue(z.clip, out var saved))
                    {
                        var data = new float[z.clip.samples];
                        z.clip.GetData(data, 0);
                        string path = $"{Folder}Audio/{z.clip.name}.wav";
                        WriteWavMono(path, data);
                        AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
                        var importer = (AudioImporter)AssetImporter.GetAtPath(path);
                        var settings = importer.defaultSampleSettings;
                        settings.loadType = AudioClipLoadType.DecompressOnLoad;
                        settings.compressionFormat = AudioCompressionFormat.PCM;
                        importer.defaultSampleSettings = settings;
                        importer.SaveAndReimport();
                        saved = AssetDatabase.LoadAssetAtPath<AudioClip>(path);
                        clips[z.clip] = saved;
                    }
                    z.clip = saved;
                    return z;
                }).ToArray();
                AssetDatabase.CreateAsset(asset, $"{Folder}{name}.asset");
                return asset;
            }
            Persist(drums, "DrumKit");
            Persist(bass, "BassVoice");
            Persist(lead, "LeadVoice");
            AgesPattern SavePattern(string name, params string[] rows)
            {
                var pattern = Pattern(rows);
                var asset = ScriptableObject.CreateInstance<AgesPattern>();
                asset.rows = pattern.rows;
                AssetDatabase.CreateAsset(asset, $"{Folder}{name}.asset");
                return asset;
            }
            SavePattern("DrumsSimple", "x.......x.......", "................", "................", "x...x...x...x...");
            SavePattern("DrumsBusy", "x.....x.x.x.....", "....x.......x...", "............x..x", "x.x.x.x.x.x.x.xx");
            AssetDatabase.SaveAssets();

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            // Load assets only now: opening the new scene unloads objects nothing references.
            song = AssetDatabase.LoadAssetAtPath<AgesSong>(Folder + "DemoSong.mid");
            var bassAsset = AssetDatabase.LoadAssetAtPath<AgesInstrument>(Folder + "BassVoice.asset");
            var leadAsset = AssetDatabase.LoadAssetAtPath<AgesInstrument>(Folder + "LeadVoice.asset");
            var camera = new GameObject("Camera") { tag = "MainCamera" };
            camera.AddComponent<Camera>();
            camera.AddComponent<AudioListener>();
            new GameObject("AGES Music World").AddComponent<AgesMusicWorld>();
            var go = new GameObject("Song Player");
            var player = go.AddComponent<AgesMusicPlayer>();
            var so = new SerializedObject(player);
            so.FindProperty("song").objectReferenceValue = song;
            var array = so.FindProperty("trackInstruments");
            array.arraySize = 4;
            array.GetArrayElementAtIndex(2).objectReferenceValue = bassAsset;
            array.GetArrayElementAtIndex(3).objectReferenceValue = leadAsset;
            so.ApplyModifiedPropertiesWithoutUndo();
            var clock = go.AddComponent<AgesMusicClock>();
            clock.player = player;
            var sync = go.AddComponent<AgesMusicBeatSync>();
            sync.clock = clock;
            sync.stepsPerBeat = 2;
            EditorSceneManager.SaveScene(scene, Folder + "MusicEditorDemo.unity");
            Check("music.editor_demo_assets", player.Song != null && bassAsset != null && File.Exists(Folder + "DrumKit.asset") && File.Exists(Folder + "DrumsBusy.asset") && File.Exists(Folder + "MusicEditorDemo.unity"), "instruments, patterns, clips and scene saved; the player has its song");
        }

        /// <summary>Only the recorded demo.</summary>
        public static void DemoOnly()
        {
            try { Record(ImportSong()); }
            catch (Exception e) { Check("music.demo", false, e.ToString()); }
            Finish();
        }

        /// <summary>Only the play-mode check.</summary>
        public static void PlayOnly()
        {
            try { PlayModeCheck(); }
            catch (Exception e) { Check("music.playmode", false, e.ToString()); Finish(); }
        }

        static void Finish()
        {
            Debug.Log($"AGES-DONE music | {_failures} failures");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        // ---- the song -------------------------------------------------------------

        static void Var(List<byte> to, int value)
        {
            var bytes = new Stack<byte>();
            bytes.Push((byte)(value & 0x7F));
            while ((value >>= 7) > 0) bytes.Push((byte)(value & 0x7F | 0x80));
            to.AddRange(bytes);
        }

        // Format 1, 960 ticks per quarter. Events are (tick, bytes); sorted by tick here.
        static byte[] Track(string name, List<(int tick, byte[] data)> events)
        {
            var body = new List<byte> { 0, 0xFF, 0x03, (byte)name.Length };
            body.AddRange(Encoding.ASCII.GetBytes(name));
            int at = 0;
            foreach (var (tick, data) in events.OrderBy(e => e.tick).ThenBy(e => (e.data[0] & 0xF0) == 0x80 ? 0 : 1))
            {
                Var(body, tick - at);
                body.AddRange(data);
                at = tick;
            }
            Var(body, SongBars * BarTicks - at);
            body.AddRange(new byte[] { 0xFF, 0x2F, 0 });
            var chunk = new List<byte> { (byte)'M', (byte)'T', (byte)'r', (byte)'k', 0, 0, (byte)(body.Count >> 8), (byte)body.Count };
            chunk.AddRange(body);
            return chunk.ToArray();
        }

        static void Note(List<(int, byte[])> to, int tick, int length, int note, int velocity)
        {
            to.Add((tick, new byte[] { 0x90, (byte)note, (byte)velocity }));
            to.Add((tick + length - 10, new byte[] { 0x80, (byte)note, 0 }));
        }

        static byte[] Midi()
        {
            var conductor = new List<(int, byte[])>
            {
                (0, new byte[] { 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20 }), // 120 bpm
                (0, new byte[] { 0xFF, 0x58, 0x04, 4, 2, 24, 8 }),
            };
            var sections = new List<(int, byte[])>();
            for (int s = 0; s < 4; s++)
            {
                var text = new List<byte> { 0xFF, 0x01, (byte)SectionNames[s].Length };
                text.AddRange(Encoding.ASCII.GetBytes(SectionNames[s]));
                sections.Add((s * 4 * BarTicks, text.ToArray()));
            }
            var bass = new List<(int, byte[])>();
            var lead = new List<(int, byte[])>();
            int[] roots = { 36, 32, 39, 34 }; // C, Ab, Eb, Bb
            for (int bar = 0; bar < SongBars; bar++)
            {
                int section = bar / 4, start = bar * BarTicks, root = roots[bar % 4];
                int[] chord = bar % 4 == 0 ? new[] { 72, 75, 79, 84 } : bar % 4 == 1 ? new[] { 72, 75, 80, 84 }
                            : bar % 4 == 2 ? new[] { 70, 75, 79, 82 } : new[] { 70, 74, 77, 82 };
                switch (section)
                {
                    case 0: // intro: long bass, one note a beat
                        Note(bass, start, BarTicks, root, 90);
                        for (int i = 0; i < 4; i++) Note(lead, start + i * 960, 480, chord[i], 70);
                        break;
                    case 1: // verse: walking eighths
                        for (int i = 0; i < 8; i++) Note(bass, start + i * 480, 480, root + (i % 2) * 12, 100);
                        Note(lead, start, 960, chord[2], 90);
                        Note(lead, start + 1440, 960, chord[1], 90);
                        break;
                    case 2: // chorus: sixteenth arpeggios
                        for (int i = 0; i < 8; i++) Note(bass, start + i * 480, 360, root + (i % 2) * 12, 115);
                        for (int i = 0; i < 16; i++) Note(lead, start + i * 240, 240, chord[i % 4] + (i / 8) * 5, 105);
                        break;
                    default: // break: held notes
                        Note(bass, start, BarTicks, root, 80);
                        Note(lead, start, 1920, chord[3], 80);
                        Note(lead, start + 1920, 1920, chord[2], 80);
                        break;
                }
            }
            var file = new List<byte> { (byte)'M', (byte)'T', (byte)'h', (byte)'d', 0, 0, 0, 6, 0, 1, 0, 4, 0x03, 0xC0 };
            file.AddRange(Track("Conductor", conductor));
            file.AddRange(Track("SECTION", sections));
            file.AddRange(Track("Bass", bass));
            file.AddRange(Track("Lead", lead));
            return file.ToArray();
        }

        static AgesSong ImportSong()
        {
            string path = Folder + "DemoSong.mid";
            var bytes = Midi();
            File.WriteAllBytes(path, bytes);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
            var song = AssetDatabase.LoadAssetAtPath<AgesSong>(path);
            Check("music.mid_import", song != null && song.Midi.SequenceEqual(bytes) && song.Id != 0,
                  song == null ? "no AgesSong from the importer" : $"{song.Midi.Length} bytes, id {song.Id:x}");
            return song;
        }

        // ---- sounds ---------------------------------------------------------------

        static AudioClip Clip(string name, float seconds, Func<float, float> sample)
        {
            var data = new float[(int)(seconds * Rate)];
            for (int i = 0; i < data.Length; i++)
                data[i] = Mathf.Clamp(sample((float)i / Rate) * Mathf.Min(1, (data.Length - i) / 480f), -1, 1);
            var clip = AudioClip.Create(name, data.Length, 1, Rate, false);
            clip.SetData(data, 0);
            clip.hideFlags = HideFlags.HideAndDontSave;
            return clip;
        }

        static AgesInstrument Instrument(float volumeDb, float release, params (AudioClip clip, int root, int min, int max)[] zones)
        {
            var instrument = ScriptableObject.CreateInstance<AgesInstrument>();
            instrument.zones = zones.Select(z => new AgesInstrument.Zone
            {
                clip = z.clip, rootNote = z.root, minNote = z.min, maxNote = z.max, minVelocity = 1, maxVelocity = 127,
            }).ToArray();
            instrument.volumeDb = volumeDb;
            instrument.release = release;
            instrument.attack = 0.002f;
            instrument.hideFlags = HideFlags.HideAndDontSave;
            return instrument;
        }

        static void Instruments(out AgesInstrument drums, out AgesInstrument bass, out AgesInstrument lead)
        {
            var random = new System.Random(7);
            float Noise() => (float)random.NextDouble() * 2 - 1;
            float Sine(float hz, float t) => Mathf.Sin(2 * Mathf.PI * hz * t);
            var kick = Clip("kick", 0.35f, t => Sine(45 + 60 * Mathf.Exp(-t * 30), t) * Mathf.Exp(-t * 11));
            var snare = Clip("snare", 0.25f, t => (Noise() * 0.6f + Sine(190, t) * 0.4f) * Mathf.Exp(-t * 18));
            float last = 0;
            var hat = Clip("hat", 0.08f, t => { float n = Noise(), high = n - last; last = n; return high * 0.4f * Mathf.Exp(-t * 60); });
            var clap = Clip("clap", 0.2f, t => Noise() * 0.5f * Mathf.Exp(-(t % 0.012f) * 200) * Mathf.Exp(-t * 14));
            var low = Clip("bass", 2.2f, t =>
            {
                float v = 0;
                for (int h = 1; h <= 5; h++) v += Sine(65.406f * h, t) / (h * h);
                return v * 0.8f * Mathf.Exp(-t * 1.2f);
            });
            var pluck = Clip("lead", 1.2f, t =>
                (Sine(523.25f, t) + 0.4f * Sine(1046.5f, t) * Mathf.Exp(-t * 6) + 0.2f * Sine(1569.75f, t) * Mathf.Exp(-t * 10))
                * 0.55f * Mathf.Exp(-t * 3));
            drums = Instrument(-3, 0.3f, (kick, 36, 36, 36), (snare, 38, 38, 38), (clap, 39, 39, 39), (hat, 42, 42, 42));
            bass = Instrument(-6, 0.08f, (low, 36, 0, 127));
            lead = Instrument(-11, 0.15f, (pluck, 72, 0, 127));
        }

        static readonly int[] DrumNotes = { 36, 38, 39, 42 };
        static readonly string[] DrumNames = { "KICK", "SNARE", "CLAP", "HAT" };

        static AgesPattern Pattern(params string[] rows)
        {
            var pattern = ScriptableObject.CreateInstance<AgesPattern>();
            pattern.rows = rows.Select((steps, r) =>
            {
                ulong on = 0;
                for (int s = 0; s < 16; s++) if (steps[s] == 'x') on |= 1UL << s;
                return new AgesPattern.Row { note = DrumNotes[r], velocity = 110, on = on };
            }).ToArray();
            pattern.hideFlags = HideFlags.HideAndDontSave;
            return pattern;
        }

        // ---- scene ----------------------------------------------------------------

        sealed class Block
        {
            public Material material;
            public Transform transform;
            public Color color;
            public float flash;
            public Block(PrimitiveType type, Vector3 at, Vector3 size, Color color)
            {
                var go = GameObject.CreatePrimitive(type);
                transform = go.transform;
                transform.position = at;
                transform.localScale = size;
                material = new Material(Shader.Find("Universal Render Pipeline/Lit"));
                material.SetFloat("_Smoothness", 0.25f);
                material.EnableKeyword("_EMISSION");
                go.GetComponent<Renderer>().sharedMaterial = material;
                this.color = color;
                Show(0.5f, 0);
            }
            public void Show(float brightness, float glow)
            {
                material.SetColor("_BaseColor", color * brightness);
                material.SetColor("_EmissionColor", color * glow);
            }
        }

        static TextMesh Label(string text, Vector3 at, float size, Color color, TextAnchor anchor, Camera camera)
        {
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            var go = new GameObject("Label " + text);
            go.transform.SetPositionAndRotation(at, camera.transform.rotation);
            var mesh = go.AddComponent<TextMesh>();
            go.GetComponent<MeshRenderer>().sharedMaterial = font.material;
            mesh.font = font;
            mesh.fontSize = 96;
            mesh.characterSize = size / 10f;
            mesh.anchor = anchor;
            mesh.color = color;
            mesh.text = text;
            return mesh;
        }

        static Camera Stage()
        {
            var data = Object.Instantiate(AssetDatabase.LoadAssetAtPath<UniversalRendererData>("Assets/Settings/VG_URP_Renderer.asset"));
            data.rendererFeatures.Clear();
            data.renderingMode = RenderingMode.ForwardPlus;
            var pipeline = UniversalRenderPipelineAsset.Create(data);
            pipeline.supportsHDR = true;
            var settings = new SerializedObject(pipeline);
            settings.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
            settings.FindProperty("m_ShadowDistance").floatValue = 45f;
            settings.FindProperty("m_ShadowCascadeCount").intValue = 4;
            settings.FindProperty("m_SoftShadowsSupported").boolValue = true;
            settings.FindProperty("m_SoftShadowQuality").intValue = 3;
            settings.ApplyModifiedPropertiesWithoutUndo();
            pipeline.hideFlags = HideFlags.HideAndDontSave;
            data.hideFlags = HideFlags.HideAndDontSave;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            GraphicsSettings.defaultRenderPipeline = pipeline;
            QualitySettings.renderPipeline = pipeline;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.22f, 0.23f, 0.28f);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.2f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48, -28, 0);
            var floor = new Block(PrimitiveType.Cube, new Vector3(0, -0.5f, 2), new Vector3(60, 1, 40), new Color(0.3f, 0.31f, 0.34f));
            floor.Show(1, 0);

            var camera = new GameObject("Camera").AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 15.5f, -15.5f);
            camera.transform.LookAt(new Vector3(0, 0, 1.2f));
            camera.fieldOfView = 43;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.03f, 0.035f, 0.05f);
            var extra = camera.GetUniversalAdditionalCameraData();
            extra.renderShadows = true;
            extra.renderPostProcessing = true;
            extra.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            extra.antialiasingQuality = AntialiasingQuality.High;
            return camera;
        }

        // ---- the recorded demo ----------------------------------------------------

        struct Request
        {
            public float at;
            public string what, when;
            public int kind;
            public MusicQuantize quantize;
            public uint index;
            public ulong bits;
            public float value;
        }

        static void Record(AgesSong song)
        {
            song.loop = true;
            song.lengthBars = SongBars;
            Instruments(out var drums, out var bass, out var lead);
            var simple = Pattern("x.......x.......", "................", "................", "x...x...x...x...");
            var busy = Pattern("x.....x.x.x.....", "....x.......x...", "............x..x", "x.x.x.x.x.x.x.xx");

            var camera = Stage();
            song = AssetDatabase.LoadAssetAtPath<AgesSong>(Folder + "DemoSong.mid"); // the new scene unloaded it
            var world = AgesMusicWorld.Instance;
            ulong songId = world.Register(song), drumsId = world.Register(drums), bassId = world.Register(bass),
                  leadId = world.Register(lead), simpleId = world.Register(simple), busyId = world.Register(busy);

            var requests = new[]
            {
                new Request { at = 3.2f, what = "Jump to CHORUS", when = "next bar", kind = AgesMusicH.AGES_MUS_CMD_JUMP_SECTION, quantize = MusicQuantize.Bar, index = 2 },
                new Request { at = 8.7f, what = "Swap drum pattern", when = "next bar", kind = AgesMusicH.AGES_MUS_CMD_SET_PATTERN, quantize = MusicQuantize.Bar, bits = busyId },
                new Request { at = 14.6f, what = "Jump to VERSE", when = "next bar", kind = AgesMusicH.AGES_MUS_CMD_JUMP_SECTION, quantize = MusicQuantize.Bar, index = 1 },
                new Request { at = 18.8f, what = "Transpose +3", when = "next bar", kind = AgesMusicH.AGES_MUS_CMD_TRANSPOSE, quantize = MusicQuantize.Bar, index = unchecked((uint)AgesMusicH.AGES_MUS_NONE), value = 3 },
                new Request { at = 22.9f, what = "Tempo 150", when = "next bar", kind = AgesMusicH.AGES_MUS_CMD_SET_TEMPO, quantize = MusicQuantize.Bar, value = 150 },
                new Request { at = 27.1f, what = "Mute lead", when = "next beat", kind = AgesMusicH.AGES_MUS_CMD_TRACK_MUTE, quantize = MusicQuantize.Beat, index = 3, value = 1 },
            };

            // Section timeline at the back.
            var sections = new Block[4];
            for (int s = 0; s < 4; s++)
            {
                float x = -9f + s * 6f;
                sections[s] = new Block(PrimitiveType.Cube, new Vector3(x, 0.4f, 8.2f), new Vector3(5.8f, 0.8f, 1.6f), SectionColors[s]);
                Label(SectionNames[s], new Vector3(x, 1.6f, 8.2f), 0.55f, Color.white, TextAnchor.MiddleCenter, camera);
            }
            var playhead = new Block(PrimitiveType.Cube, new Vector3(-12, 1f, 8.2f), new Vector3(0.18f, 2f, 2.2f), Color.white);
            playhead.Show(1, 0.8f);

            // Step sequencer grid: 4 rows of 16 steps.
            var cells = new Block[4, 16];
            for (int r = 0; r < 4; r++)
            {
                float z = 4.6f - r * 1.15f;
                Label(DrumNames[r], new Vector3(-9.4f, 0.4f, z), 0.4f, new Color(0.8f, 0.82f, 0.9f), TextAnchor.MiddleRight, camera);
                for (int s = 0; s < 16; s++)
                    cells[r, s] = new Block(PrimitiveType.Cube, new Vector3(-8.5f + s * 1.1f + (s / 4) * 0.15f, 0.15f, z),
                                            new Vector3(0.95f, 0.3f, 0.95f), new Color(0.95f, 0.75f, 0.2f));
            }

            // Beat lamps in front, and a jumping bar for each of the two instrument tracks.
            var lamps = new Block[4];
            for (int b = 0; b < 4; b++)
                lamps[b] = new Block(PrimitiveType.Cylinder, new Vector3(-3f + b * 2f, 0.35f, -1.4f), new Vector3(1.4f, 0.35f, 1.4f),
                                     b == 0 ? new Color(1f, 0.25f, 0.2f) : new Color(0.25f, 0.85f, 1f));
            var bassBar = new Block(PrimitiveType.Cube, new Vector3(-8f, 0.5f, -1.4f), new Vector3(2.6f, 1, 1.4f), new Color(0.2f, 0.9f, 0.5f));
            var leadBar = new Block(PrimitiveType.Cube, new Vector3(8f, 0.5f, -1.4f), new Vector3(2.6f, 1, 1.4f), new Color(1f, 0.35f, 0.75f));
            var bassName = Label("BASS", new Vector3(-8f, 0.1f, -3.1f), 0.4f, Color.white, TextAnchor.MiddleCenter, camera);
            var leadName = Label("LEAD", new Vector3(8f, 0.1f, -3.1f), 0.4f, Color.white, TextAnchor.MiddleCenter, camera);

            var status = Label("", new Vector3(0, 1.5f, 11.2f), 0.85f, Color.white, TextAnchor.MiddleCenter, camera);
            var command = Label("", new Vector3(0, 0.3f, -4.6f), 0.7f, Color.white, TextAnchor.MiddleCenter, camera);

            var audio = new NativeArray<float>(PerFrame * 2, Allocator.Persistent);
            var events = new NativeArray<AgesMusEvent>(512, Allocator.Persistent);
            var item = new NativeArray<AgesMusRenderItem>(1, Allocator.Persistent);
            var pcm = new List<float>(Rate * Seconds * 2);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            var pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            AgesMusPlayer player = default;
            var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            var stills = Path.Combine(home, "Videos/ages/music/frames-2026-12-11");
            var video = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "Library/MusicDemo");
            if (Directory.Exists(video)) Directory.Delete(video, true);
            Directory.CreateDirectory(video);
            Directory.CreateDirectory(stills);
            try
            {
                ref AgesMusApi api = ref MusicSystem.Handle.Api;
                void* context = MusicSystem.Handle.Context;
                var desc = new AgesMusPlayerDesc
                {
                    size = (uint)sizeof(AgesMusPlayerDesc), version = AgesMusicH.AGES_MUS_PLAYER_DESC_VERSION,
                    song_id = songId, sample_rate = Rate, flags = (uint)AgesMusicH.AGES_MUS_PLAYER_AUTOPLAY,
                };
                AgesCore.Check(api.player_create(context, &desc, &player), "player_create");
                var owner = player;
                void Post(int kind, MusicQuantize quantize, uint index, ulong bits, float value, uint tag)
                {
                    var c = new AgesMusCommand
                    {
                        player = owner, kind = kind, quantize = (int)quantize, index = index, bits = bits, value = value, tag = tag,
                    };
                    AgesCore.Check(MusicSystem.Handle.Api.player_post(MusicSystem.Handle.Context, &c, 1), "player_post");
                }
                Post(AgesMusicH.AGES_MUS_CMD_BIND_TRACK, MusicQuantize.Now, 2, bassId, 0, 0);
                Post(AgesMusicH.AGES_MUS_CMD_BIND_TRACK, MusicQuantize.Now, 3, leadId, 0, 0);
                Post(AgesMusicH.AGES_MUS_CMD_BIND_SEQUENCE, MusicQuantize.Now, 0, drumsId, 0, 0);
                Post(AgesMusicH.AGES_MUS_CMD_SET_PATTERN, MusicQuantize.Now, 0, simpleId, 0, 0);

                var rows = simple;
                int next = 0, pending = -1, appliedFrame = -1000, applied = 0, offBar = 0, drumHits = 0, bassHits = 0, leadHits = 0, dropped = 0;
                float bassHeight = 1, leadHeight = 1, peak = 0;
                bool finite = true;
                var heard = new List<int>();
                int[] stillAt = { 75, 108, 135, 285, 465, 840 };
                string appliedText = "";
                for (int frame = 0; frame < Fps * Seconds; frame++)
                {
                    float time = (float)frame / Fps;
                    if (next < requests.Length && time >= requests[next].at)
                    {
                        var r = requests[next];
                        Post(r.kind, r.quantize, r.index, r.bits, r.value, (uint)next + 1);
                        pending = next++;
                    }
                    *(AgesMusRenderItem*)item.GetUnsafePtr() = new AgesMusRenderItem
                    {
                        player = player, @out = (float*)audio.GetUnsafePtr(), out_channels = 2,
                    };
                    var packet = new AgesMusRenderPacket
                    {
                        size = (uint)sizeof(AgesMusRenderPacket), version = AgesMusicH.AGES_MUS_RENDER_PACKET_VERSION,
                        items = (AgesMusRenderItem*)item.GetUnsafePtr(), events = (AgesMusEvent*)events.GetUnsafePtr(),
                        item_count = 1, frames = PerFrame, events_per_item = 512,
                    };
                    AgesCore.Check(api.render_range(context, &packet, 0, 1), "render_range");
                    AgesCore.Check(item[0].status, "render item");
                    for (int i = 0; i < PerFrame * 2; i++)
                    {
                        float v = audio[i];
                        finite &= float.IsFinite(v);
                        peak = Mathf.Max(peak, Mathf.Abs(v));
                        pcm.Add(v);
                    }
                    var state = new AgesMusPlayerState
                    {
                        size = (uint)sizeof(AgesMusPlayerState), version = AgesMusicH.AGES_MUS_PLAYER_STATE_VERSION,
                    };
                    AgesCore.Check(api.player_state(context, &player, 1, &state), "player_state");

                    for (int i = 0; i < Math.Min(item[0].event_count, 512u); i++)
                    {
                        var e = events[i];
                        if (e.kind == AgesMusicH.AGES_MUS_EVENT_NOTE_ON)
                        {
                            if (e.index == AgesMusicH.AGES_MUS_MAX_TRACKS)
                            {
                                int row = Array.IndexOf(DrumNotes, (int)e.bits), step = (e.tick / StepTicks) % 16;
                                if (row >= 0) { cells[row, step].flash = 1; drumHits++; }
                            }
                            else if (e.index == 2) { bassHeight = 0.6f + ((int)e.bits - 30) * 0.12f; bassBar.flash = 1; bassHits++; }
                            else if (e.index == 3) { leadHeight = 0.6f + ((int)e.bits - 68) * 0.12f; leadBar.flash = 1; leadHits++; }
                        }
                        else if (e.kind == AgesMusicH.AGES_MUS_EVENT_BEAT) lamps[((int)e.index - 1) & 3].flash = 1;
                        else if (e.kind == AgesMusicH.AGES_MUS_EVENT_CUE)
                        {
                            var r = requests[e.tag - 1];
                            applied++;
                            // A bar or beat command must take effect on that boundary.
                            int unit = r.quantize == MusicQuantize.Bar ? BarTicks : 960;
                            if (r.kind != AgesMusicH.AGES_MUS_CMD_JUMP_SECTION && e.tick % unit > 64) offBar++;
                            appliedText = $"{r.what}: applied on the {(r.quantize == MusicQuantize.Bar ? "bar" : "beat")} line";
                            appliedFrame = frame;
                            pending = -1;
                            if (r.kind == AgesMusicH.AGES_MUS_CMD_SET_PATTERN) rows = busy;
                            if (r.kind == AgesMusicH.AGES_MUS_CMD_JUMP_SECTION) heard.Add(state.section);
                        }
                        else if (e.kind == AgesMusicH.AGES_MUS_EVENT_DROPPED) dropped++;
                    }

                    int section = Mathf.Clamp(state.section, 0, 3), head = (state.tick / StepTicks) % 16;
                    for (int s = 0; s < 4; s++) sections[s].Show(s == section ? 1 : 0.22f, s == section ? 0.35f : 0);
                    var at = playhead.transform.position;
                    at.x = -11.9f + 23.8f * state.tick / (SongBars * BarTicks);
                    playhead.transform.position = at;
                    for (int r = 0; r < 4; r++)
                        for (int s = 0; s < 16; s++)
                        {
                            var cell = cells[r, s];
                            bool on = (rows.rows[r].on & (1UL << s)) != 0;
                            cell.Show((on ? 0.75f : 0.12f) + (s == head ? 0.25f : 0), cell.flash * 2.2f);
                            var size = cell.transform.localScale;
                            size.y = 0.3f + cell.flash * 0.9f;
                            cell.transform.localScale = size;
                            cell.flash *= 0.72f;
                        }
                    foreach (var lamp in lamps)
                    {
                        lamp.Show(0.2f + lamp.flash * 0.8f, lamp.flash * 1.6f);
                        lamp.flash *= 0.8f;
                    }
                    void Bar(Block bar, float height)
                    {
                        height = Mathf.Max(0.4f, height) * (0.45f + 0.55f * bar.flash);
                        var p = bar.transform.position;
                        p.y = height / 2;
                        bar.transform.position = p;
                        var size = bar.transform.localScale;
                        size.y = height;
                        bar.transform.localScale = size;
                        bar.Show(0.35f + 0.65f * bar.flash, bar.flash * 0.8f);
                        bar.flash *= 0.87f;
                    }
                    Bar(bassBar, bassHeight);
                    Bar(leadBar, leadHeight);

                    status.text = $"{SectionNames[section]}    bar {state.bar}  beat {(int)state.beat}    {state.bpm:0} BPM";
                    if (pending >= 0)
                    {
                        var r = requests[pending];
                        command.text = $"Requested: {r.what}  (waiting for {r.when})";
                        command.color = new Color(1f, 0.85f, 0.2f);
                    }
                    else if (frame - appliedFrame < Fps * 2)
                    {
                        command.text = appliedText;
                        command.color = new Color(0.35f, 1f, 0.45f);
                    }
                    else command.text = "";

                    var request = new RenderPipeline.StandardRequest { destination = target };
                    if (frame == 0)
                        for (int warm = 0; warm < 4; warm++) RenderPipeline.SubmitRenderRequest(camera, request);
                    RenderPipeline.SubmitRenderRequest(camera, request);
                    RenderTexture.active = target;
                    pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    RenderTexture.active = null;
                    var png = pixels.EncodeToPNG();
                    File.WriteAllBytes($"{video}/frame_{frame:D5}.png", png);
                    int still = Array.IndexOf(stillAt, frame);
                    if (still >= 0) File.WriteAllBytes($"{stills}/still_{still + 1}.png", png);
                }
                WriteWav(video + "/audio.wav", pcm);
                Check("music.audio", finite && peak > 0.1f, $"peak {peak:0.00}, finite {finite}, {pcm.Count / 2} frames");
                Check("music.commands_applied", applied == requests.Length && offBar == 0,
                      $"{applied}/{requests.Length} cue events, {offBar} off their boundary");
                Check("music.section_jumps", heard.SequenceEqual(new[] { 2, 1 }), "sections after the jumps: " + string.Join(",", heard));
                Check("music.notes", drumHits > 50 && bassHits > 20 && leadHits > 20 && dropped == 0,
                      $"drum {drumHits}, bass {bassHits}, lead {leadHits}, dropped reports {dropped}");
            }
            finally
            {
                if (player.id != 0) MusicSystem.Handle.Api.player_destroy(MusicSystem.Handle.Context, player);
                audio.Dispose();
                events.Dispose();
                item.Dispose();
                world.Shutdown();
                Object.DestroyImmediate(world.gameObject);
                target.Release();
            }
        }

        static void WriteWav(string path, List<float> samples)
        {
            using var w = new BinaryWriter(File.Create(path));
            int bytes = samples.Count * 2;
            w.Write(Encoding.ASCII.GetBytes("RIFF"));
            w.Write(36 + bytes);
            w.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
            w.Write(16);
            w.Write((short)1);
            w.Write((short)2);
            w.Write(Rate);
            w.Write(Rate * 4);
            w.Write((short)4);
            w.Write((short)16);
            w.Write(Encoding.ASCII.GetBytes("data"));
            w.Write(bytes);
            foreach (var s in samples) w.Write((short)(Mathf.Clamp(s, -1, 1) * 32767));
        }

        // ---- play mode: the component renders on the audio thread -----------------

        static void PlayModeCheck(Action done = null)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var song = AssetDatabase.LoadAssetAtPath<AgesSong>(Folder + "DemoSong.mid");
            Check("music.playmode_song_loaded", song != null, song == null ? "song asset is null" : $"song {song.Id:x}");
            // No domain reload, so this method's callbacks survive entering play mode.
            bool oldEnabled = EditorSettings.enterPlayModeOptionsEnabled;
            var oldOptions = EditorSettings.enterPlayModeOptions;
            EditorSettings.enterPlayModeOptionsEnabled = true;
            EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload;

            AgesMusicPlayer player = null;
            AgesMusicClock clock = null;
            int beats = 0;
            double started = 0, entered = EditorApplication.timeSinceStartup;
            void Tick()
            {
                try
                {
                    double now = EditorApplication.timeSinceStartup;
                    if (!EditorApplication.isPlaying)
                    {
                        if (now - entered > 60) throw new Exception("play mode did not start");
                        return;
                    }
                    if (player == null)
                    {
                        AudioListener.volume = 0; // nothing from a batch run on the speakers
                        new GameObject("Listener").AddComponent<AudioListener>();
                        var go = new GameObject("Player");
                        go.SetActive(false);
                        go.AddComponent<AudioSource>();
                        player = go.AddComponent<AgesMusicPlayer>();
                        var serialized = new SerializedObject(player);
                        serialized.FindProperty("song").objectReferenceValue = song;
                        serialized.ApplyModifiedPropertiesWithoutUndo();
                        clock = go.AddComponent<AgesMusicClock>();
                        clock.player = player;
                        player.OnBeat.AddListener((_, _) => beats++);
                        go.SetActive(true);
                        started = now;
                        return;
                    }
                    if (now - started < 5) return;
                    Check("music.playmode_component", beats >= 4 && clock.Bar >= 2 && player.LostEvents == 0,
                          $"{beats} beats, clock bar {clock.Bar} after 5 s, {player.LostEvents} events lost, source playing {player.GetComponent<AudioSource>().isPlaying}, state {(player.TryGetState(out var st) ? st.transport + "/" + st.frames_rendered : "none")}, output {AudioSettings.outputSampleRate} Hz, dsp time {AudioSettings.dspTime:0.0}");
                }
                catch (Exception e)
                {
                    Check("music.playmode_component", false, e.ToString());
                }
                EditorApplication.update -= Tick;
                EditorSettings.enterPlayModeOptionsEnabled = oldEnabled;
                EditorSettings.enterPlayModeOptions = oldOptions;
                if (done != null) done(); else Finish();
            }
            EditorApplication.update += Tick;
            EditorApplication.isPlaying = true;
        }
    }
}

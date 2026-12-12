# Spike S0: how a voice reaches the audio thread

Unity 6000.7.0f1, Linux, AMD RYZEN AI MAX+ 395 w/ Radeon 8060S, 48 kHz, DSP buffer 1024.

## Question

Is there a public, stable API that runs a native or Burst generator per `AudioSource` on the audio thread, and how does it
compare with `OnAudioFilterRead`?

## Answer: yes, and the Voice path uses it

`UnityEngine.Audio.IAudioGenerator` with `AudioSource.generator` (the scriptable audio pipeline) is public and not marked
experimental. The generator is a Burst struct (`GeneratorInstance.IRealtime.Process`) with a main-thread `IControl<T>`
that picks the speaker mode and sample rate. `AgesAudioGraphSource` implements it and calls
`ages_ag_shim_render_voice_into`, so the source keeps Unity's volume, 3D panning, rolloff and mixer routing, with no
clip. The shim also keeps `render_voice` (multiply into a constant-one clip) for `OnAudioFilterRead`.

## Measurement

64 sources, each one sine voice, real voice limit raised to 128; the mixer pumped with `AudioRenderer` for 6 s of audio
after 1 s warm-up. Time is the main-thread wall time of `AudioRenderer.Render`.

| Case | ms per second of audio | of which graph DSP (shim counter) | the rest |
|---|---|---|---|
| no sources | 0.88 | 0 | 0.88 |
| 64 sources, constant-one clip only | 3.89 | 0 | 3.89 |
| 64 sources, clip + `OnAudioFilterRead` voice | 27.99 | 18.51 | 9.48 |
| 64 sources, generator voice | 23.84 | 16.28 | 7.56 |

- `OnAudioFilterRead` + DC clip for 64 sources costs about 9.5 ms per second of audio outside the DSP (about 1 % of real
  time), the generator about 7.6 ms. All four runs reached the master at the same peak (0.707) where they make sound.
- The DSP column differs by about 2 ms between the two paths although the work is the same; treat differences of that
  size as noise. One run each, on a shared machine.
- Wall time of the pumping thread would hide work Unity moved to other threads.

Reproduce: `-batchmode -force-vulkan -executeMethod Ages.Audiograph.Spike.SpikeS0.Run`
(`Assets/AgesSamples/AudioGraph/Spike`).

## Follow-up: manual check

An automated version runs the same scene for 60 s of audio (`Ages.Audiograph.Sample.ValidateSample.Run`); it cannot
judge by ear, and it does not use a real audio device.

1. Open the project, then the scene `Assets/AgesSamples/AudioGraph/Sample/Content/AudioGraphSample.unity`.
2. In Project Settings > Audio, set System Sample Rate to 48000. Enter Play mode.
3. Leave the 64 drones and the footsteps on for 60 s. The line "underruns" at the top left must stay 0 (also visible in
   `Window > AGES > Audio Graph > Voices`).
4. Press a note under "Synth pad" (the pad sustains), then press **Hot swap the audio library**. "Last swap gap" must
   read 0.0 ms and the held note must not click. Repeat a few times.
5. To hear a changed library, rebuild it first (`scripts/build.sh`, then copy `libages_audiograph` into the package's
   `Plugins` folder) and press the button.

Swapping saves and reloads every voice's state within the 85 ms reserve. The runtime track measured about 46 ms for 32
mixed voices and about 207 ms for 64 synth pads with reverb (39 MB of reverb state), so a project with many reverb voices
needs a wider reserve. The sample has one reverb voice. *Later (commit ef2eba56):* saving only the state a restore needs
cut 64 synth voices to 11.7 MB and about 67 ms save plus load; the merge run's slowest swap in the sample was 10.7 ms.

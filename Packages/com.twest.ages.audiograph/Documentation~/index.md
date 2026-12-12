# AGES Audio Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Make a sound

1. `Assets > Create > AGES > Audio Graph > Audio Graph`, then double-click it.
2. Add nodes (right-click or Space). Parameters are **Input** variables on the blackboard, values your game reads are
   **Output** variables, and **Local** variables carry a value from one block to the next.
3. Wire the sound into an **Audio Output** node. **On Play** fires when a voice starts; a trigger into **On Finished**
   ends it.
4. Save. The importer compiles the file into an `AgesAudioGraph` asset; problems show on the nodes and in the Console.
5. `GameObject > AGES > Audio Graph > Audio Graph Source`, assign the graph, enter Play mode.

## From code

```csharp
var source = GetComponent<AgesAudioGraphSource>();
source.Play();
source.SetFloat("Cutoff", 2000f);
source.Trigger("Step");
```

## While it plays

With the graph open in Play mode, every node output shows its level (audio) or value on its port, for the selected
source's voice. Saving the graph swaps the new version into the playing voices: nodes keep their state unless they
changed.

## Many voices: buses

An `AgesAudioGraphBus` points at a mixer group that carries the **AGES Graph Bus** effect (same Bus number). Sources
that name the bus are mixed inside that effect in one library call, without one `AudioSource` voice each.

## Watching and hot swapping

`Window > AGES > Audio Graph > Voices` lists playing voices, audio thread load and underruns. **Hot Swap** reloads the
rebuilt library while the voices keep playing.

## Troubleshooting

| Symptom | Check |
|---|---|
| Silence on a bus | the group has the AGES Graph Bus effect with the same Bus number, and the bus object is enabled |
| An audio buffer is silent | its clip's Load Type is Decompress On Load |
| "does not match this package" | rebuild the shim with `scripts/build_ag_shim.sh` and restart the editor |

# AGES: full scope (every UE 5.9 system except AI-art)

> UE product names are left out of the source paths below: `<audio-graph>`, `<many-lights>`, `<gi>`, `<particles>` and `<virtual-geometry>` stand for folder names, files lose the matching prefix (`ML` and `VG` where one is kept). Exact paths are in the `epic/` and `EpicDerived/` headers and notices.

*Scope survey: every Unreal Engine 5.9 system except generative/AI content-creation tools is a candidate for a port. Systems Unity already has, and physics, are included. The rows below are a planning list; what is built is in `docs/STATUS.md`.*

## 1. How this was made

- **Source:** tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd` (read through the GitHub REST API).
- **Method:** recursive tree listings (one call each) for `Engine/Source/Runtime`, `Engine/Shaders` and each of the 85 top-level folders in `Engine/Plugins`; 2,107 modules found by their `*.Build.cs`. Then ~50 `Build.cs` files and ~30 `.tps` third-party notices were read. About 300 API calls in all; no module source was downloaded.
- **"UE lines"** = bytes of `.h/.cpp/.inl/.ispc/.usf/.ush` in the runtime modules ÷ 32, rounded (k = thousand). It includes headers and UObject glue, so a port usually keeps 30–60% of it. Editor, developer and test modules aren't counted.
- **Effort** uses ARCHITECTURE §8's scale for one strong developer: **S** < 2 weeks, **M** 2–8 weeks, **L** 2–6 months, **XL** > 6 months. Editor tooling is still about half the work of each non-rendering row.
- **ABI fit** (native C ABI library + thin Unity binding):
  - **High:** algorithms over flat arrays, little or no GPU, host does I/O.
  - **Med:** a large GPU part (portable HLSL + URP pass adapter), or many host callbacks.
  - **Low:** bound to UE's renderer, material compiler, UObject or editor; mostly a rewrite.

## 2. Legal findings that apply everywhere

1. **The EULA has no express patent licence to us.** §2 grants "use, reproduce, distribute, display, perform, and modify" and says no other rights are granted. "Patent" appears only in §6 (we must not use the code to support a patent claim against Epic) and §12 (indemnity), while §5 gives *Epic* patent-style rights ("make, use, sell…") in our public changes. So Epic's own patents, and every third-party patent, are outside the licence. A freedom-to-operate check should cover the rendering and simulation techniques flagged below, not just the ML deformer.
2. **Third-party code inside Epic modules keeps its own licence** (EULA §9(b) "Third-Party Software"; terms in `Engine/Source/ThirdParty/Licenses`). Each port lists every `.tps` file under the folders it ports from, copies the licence into `third_party/` or the derived file's notice, and records it in `SOURCES.md`.
3. **Never port (custom or missing licences), even inside systems that are in scope:**

   | Code | Where | Why |
   |---|---|---|
   | GPU skin cache | `Engine/Private/GPUSkinCache*`, `Renderer` skinning | "Custom agreement between Epic/Microsoft" |
   | FXAA | `Shaders/Private/FXAA*` | "Custom agreement between Epic/NVIDIA" |
   | SpeedTree wind | `Engine/Private/SpeedTreeWind*` | SpeedTree SDK licence |
   | Motion blur reconstruction | `Shaders/Private/MotionBlur/MotionBlurApply*` | "None available" (paper code, no licence) |
   | AnimDynamics solver reference | `Engine/Private/Animation/AnimPhysicsSolver*` | "Sandbox", "Web URL not available" |
   | smbPitchShift | `Harmonix/.../HarmonixDsp/.../Stretchers` | licence folder is under `Restricted/NotForLicensees` |
   | Vendor GPU extensions | `Shaders/Shared/ThirdParty/{NVIDIA,AMD,Intel}` | NVAPI / AGS / Intel SDK headers |
   | Oodle, Bink | `OodleDataCompression`, `Media/BinkMedia` | RAD SDK binaries, redistributable only inside UE products |
   | Console and GDK code | `Microsoft/GDK*`, platform folders | NDA platform SDKs |

4. **Copyleft to watch:**
   - **Eigen** (MPL-2.0; UE builds it with `EIGEN_MPL2_ONLY`) is linked by Chaos, hair, pose search, AnimGraphRuntime and geometry. MPL is file-level, so it doesn't relicense Epic code, but rule 4 in ARCHITECTURE §1a says "no copyleft". **Decision taken:** MPL-2.0 is allowed unmodified in `third_party/`.
   - **fTetWild** (MPL-2.0) in geometry: same question.
   - **LASzip** (LGPL-2.1) in the point-cloud plugin: never link it.
   - **VerseVM** carries JavaScriptCore-derived code (WebKit, LGPL parts): excluded.
5. **Permissive third-party code found** (fine with notices): voro++ (LBNL BSD-style), Recast/Detour (zlib), nanoflann (BSD), Ogg/Vorbis (BSD), PFFFT (BSD-like), GTEngine / geometry3Sharp (Boost), Shewchuk predicates (public domain), Clipper2 (Boost), xatlas (MIT), MikkTSpace (zlib-style), Intel TBB (Apache-2.0), Bend screen-space shadows (Apache-2.0), Separable SSS and SMAA (MIT-style), Gruenschloss Halton samplers (MIT), ACES (AMPAS), ltc-sheen and real-time glint (permissive), Resonance Audio (Apache-2.0), RtAudio (MIT-style). ISPC kernels (`.ispc`) are Epic code; the ISPC compiler (BSD-3) becomes a build dependency, or we compile the scalar fallbacks.
6. **Trademarks:** besides the feature names already avoided (`scripts/release_check.sh` has the list), keep **Mutable**, **Harmonix**, **Mover**, **Iris**, **Verse**, **Sequencer**, **MetaHuman** and **RigLogic** out of our names. The library ids below are ours.

## 3. Already in progress (not re-scoped)

Virtual geometry; native core / loader / binding; smart objects + state machines (`sobj`, `hsm`); retargeting + full-body IK; motion matching, inertialization, motion warping; ability system with prediction; procedural generation graph; world streaming; virtual shadow maps; replay recorder; ML deformer.

> **Status:** see `docs/STATUS.md` for what is built. The ML deformer is not built.

New modules found that belong to those tracks (they belong in those systems, not in separate ones):
- **World streaming:** `Experimental/FastGeoStreaming` (16k), `Runtime/LevelStreamingPersistence` (4k), `Engine/Private/WorldPartition` HLOD parts (13k).
- **Procedural generation graph:** `Experimental/WaveFunctionCollapse` (2k; MIT original, Epic's `.tps` marks it P4-only, so check before porting), `PCGInterops` (6k).
- **Motion matching:** `Animation/BlendStack` (3k) is used by pose search; `Chooser` (12k) is scheduled separately as row 14.
- **ML deformer:** the generators (`MLDeformer/ChaosClothGenerator`, `ChaosFleshGenerator`) wait for rows 6 and 33.

## 4. Catalogue

Library ids are proposals (`ages_<id>`, package `com.twest.ages.<id>`).

### 4.1 Physics (Chaos-style)

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 1 | **Physics core**: rigid bodies, collision, joints, islands, scene queries (`phys`) | `Runtime/Experimental/Chaos` (rigid parts), `ChaosCore`, `PhysicsCore`, `Experimental/RigidPhysics`, `ChaosSpatialPartitions` | ~250k (port ~120k) | Eigen (MPL), ISPC kernels; no known patents (FTO for PBD-style rigid solvers) | PhysX 3D physics; Unity Physics / Havok for ECS | High (threading needs an ABI decision, see brief) | core | XL | **1** |
| 6 | **Cloth** (`cloth`) | `Plugins/ChaosCloth`, `Runtime/ClothingSystemRuntime*`, Chaos PBD/XPBD soft-body solver, `ChaosClothAsset` runtime | ~110k | NVIDIA research (PBD/XPBD, long-range attachments): FTO check | Cloth component (old PhysX-era, CPU, limited) | High | 1 (math/geometry milestone) | L | 2 |
| 7 | **Vehicles** (`vehicle`) | `Experimental/ChaosVehicles/ChaosVehiclesCore`, `ChaosVehiclesPlugin`, `ChaosModularVehicle` | ~30k | none found | WheelCollider only | High (sim core is pure maths) | 1 (or Unity rigid bodies through the host) | M | 2 |
| 16 | **Destruction**: geometry collections, fields, fracture, caching (`destruct`) | Chaos `GeometryCollection`, `GeometryCollectionEngine`, `FieldSystem`, `Voronoi` (voro++), `PlanarCutPlugin`, `Fracture` runtime, `ChaosCaching`, `ISMPool` | ~120k | voro++ (BSD-style), Eigen, ISPC | nothing | Med (instanced rendering of pieces) | 1, 2 | XL | 3 |
| 17 | **Physics-driven animation**: physics control, ragdolls, rigid-body anim node (`physanim`) | `Animation/PhysicsControl`, `Engine/Private/PhysicsEngine` (physics asset, constraints), `AnimGraphRuntime` rigid-body node | ~60k | AnimPhysicsSolver reference has no licence: never port | Ragdoll wizard + joints (PhysX) | High | 1, retargeting anim core | L | 3 |
| 33 | **Soft bodies (FEM flesh)** (`flesh`) | `Experimental/ChaosFlesh`, Chaos `Deformable` | ~37k | FTO (FEM muscle/flesh) | nothing | High | 1, 6 | L | 4 |
| — | Character movement on physics | `Experimental/ChaosMover` (30k) | | | | | 1, 5 | | milestone of row 5 |

### 4.2 Geometry and content

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 2 | **Geometry processing**: dynamic mesh, booleans, simplify, remesh, UVs, SDF/voxel ops (`geom`) | `Runtime/GeometryCore`, `GeometryProcessing/{DynamicMesh,GeometryAlgorithms}`, later `GeometryScripting` | ~420k (port subset ~100k) | GTEngine, geometry3Sharp (Boost), predicates (PD), Clipper2, xatlas, MikkTSpace, TBB; Eigen and fTetWild (MPL) | ProBuilder (editor modelling); no runtime booleans/remesh | High | core | L (subset) | **1** |
| 9 | **Customizable characters** (Mutable-style) (`custom`) | `Mutable/MutableRuntime` (+ `MutableTools` as an offline compiler, `CustomizableObject` for the data model) | ~190k | no `.tps`; "Mutable" is an Epic product name | nothing | High (runtime VM over mesh/image ops) | 2 helps | XL | 2 |
| 8 | **Gaussian splats** (`splat`) | `Plugins/GaussianSplat` | ~14k | no `.tps`; never take code from Inria's reference (non-commercial); FTO for 3DGS filings | nothing first-party | Med (GPU sort + raster) | core | M | 2 |
| 25 | **Mesh deformer graph** (`deform`) | `Animation/DeformerGraph` (OptimusCore), `Runtime/ComputeFramework` | ~56k | none | nothing (deformation compute only in Entities Graphics) | Med (graph → HLSL kernels) | anim core | L | 3 |
| 40 | **Texture graph** (`texgraph`) | `Plugins/TextureGraph` (engine) | ~41k | none | nothing (Substance is third-party) | Med | core | L | 4 |
| 50 | **Point clouds** (`points`) | `Enterprise/LidarPointCloud` runtime | ~16k | **LASzip LGPL-2.1: never link**; libE57 (Boost), Xerces (Apache) | none first-party | Med | core | M | 5 |

### 4.3 Rendering (URP binding; portable HLSL + pass adapters, like VSM)

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today (URP) | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 4 | **Sky, atmosphere, clouds and fog** (`sky`) | `Renderer/Private/{SkyAtmosphere,VolumetricCloud,VolumetricFog*,LocalFogVolume}Rendering`, matching `Shaders/Private` files, height fog, Engine components | ~30k | none found (Hillaire's sky model is Epic's own paper) | HDRP has PBR sky, clouds, volumetric fog; **URP has only basic fog** | Med | core | M–L | **1** |
| 13 | **Celestial ephemeris + day cycle** (`ephem`) | `Runtime/CelestialVault` (VSOP87 tables), `Experimental/DaySequence` | ~125k (mostly tables) | VSOP87 is public scientific data | nothing | High | 4 | M | 2 |
| 18 | **Hair strands** (`hair`) | `Runtime/HairStrands` (Core, Deformer, Solver), `Renderer/Private/HairStrands`, `Shaders/Private/HairStrands`, plugin shaders | ~140k | Eigen; groom import from Alembic (BSD) | nothing first-party | Med | anim core | XL | 3 |
| 19 | **Landscape / terrain** (`terrain`) | `Runtime/Landscape` (runtime: LOD, components, grass, collision data), `Foliage`, landscape shaders | ~130k (runtime subset ~50k) | none | Terrain (old) | Med–Low (much is editor) | 22 helps, 24 | XL | 3 |
| 20 | **Water + buoyancy** (`water`) | `Experimental/Water`, `WaterAdvanced`, `Experimental/Buoyancy`, `SingleLayerWater` rendering | ~56k | none | HDRP Water; URP nothing | Med | 1 or host bodies; 19 optional | L | 3 |
| 21 | **Wind + vegetation** (`wind`) | `Experimental/DynamicWind`, `Runtime/Foliage` instancing | ~40k | **SpeedTreeWind never ported** | WindZone (basic), terrain details | Med | core | M | 3 |
| 22 | **Mesh + global distance fields** (`sdf`) | `Renderer/Private/DistanceField*`, `Shaders/Private/DistanceField*`; mesh SDF builder lives in `Developer/MeshUtilities` (Embree, Apache-2.0) | ~25k | Embree (Apache) for baking | VFX Graph SDF bake tool (partial) | Med | 2 | L | 3 |
| 23 | **Screen-space lighting**: SSR, GTAO, contact shadows, separable SSS (`sslight`) | `Renderer/Private` SSR/AO/`Shadows` (Bend), `Shaders/Private` SSRT, GTAO, SeparableSSS | ~15k | Bend SSS (Apache), Separable SSS (MIT-style) | SSAO only; no SSR in URP | Med | core | M | 3 |
| 24 | **Runtime virtual texturing** (`vt`) | `Renderer/Private/VT`, `Engine/Private/VT`, VT shaders | ~30k | none | Streaming VT is HDRP-only | Med | `pagepool` | L | 3 |
| 29 | **Dynamic GI + reflections** (like UE dynamic GI) (`gi`) | `Renderer/Private/<gi>`, `Shaders/Private/<gi>`, `the GI path tracing folder` | ~105k | none found; FTO (surface-cache GI) | Surface Cache GI (6.7), APV, HDRP SSGI/RTGI | Low–Med | 22; VG and VSM optional | XL | 4 |
| 30 | **Many lights** (like UE many-light sampling) (`manylight`) | `Renderer/Private/<many-lights>`, `Shaders/Private/<many-lights>` | ~23k | Halton samplers (MIT); FTO (stochastic lighting) | Forward+ clustered lights | Low–Med | 22 or ray tracing | L | 4 |
| 38 | **Volumetrics**: heterogeneous volumes, sparse volume textures (`volume`) | `Renderer/Private/HeterogeneousVolumes`, `SparseVolumeTexture` (Engine + Renderer) | ~41k | OpenVDB (MPL) only in the editor importer | nothing in URP | Med | 4 | L | 4 |
| 39 | **Post-processing extras**: diaphragm DOF, local exposure, FFT bloom, lens flares (`post`) | `Renderer/Private/PostProcess`, `Shaders/Private/{DiaphragmDOF,PostProcess*}` | ~30k (subset) | **FXAA and motion-blur reconstruction never ported**; SMAA (MIT), ACES (AMPAS) | URP post stack | Med | core | M–L | 4 |
| 44 | **Layered materials** (Substrate-style) (`layermat`) | `Renderer/Private/Substrate`, `Shaders/Private/Substrate` | ~86k | glint and sheen LTC code (permissive) | Shader Graph; HDRP StackLit | Low (bound to UE's material compiler) | core | XL | 5 |
| 45 | **Path tracer + denoisers** (`pathtrace`) | `Renderer/Private/PathTracing*`, `Shaders/Private/PathTracing`, `Experimental/NFORDenoise` | ~40k | none | HDRP only | Low (no URP ray-tracing pipeline) | URP RT support | L | 5 |
| 46 | **Temporal upscaler** (TSR-style) (`upscale`) | `Shaders/Private/TemporalSuperResolution`, renderer setup | ~17k | none | STP | Med | core | M | 5 |

### 4.4 Audio (Unity binding through the Native Audio Plugin SDK)

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 3 | **Procedural audio graph + DSP** (like UE's audio graph) (`audiograph`) | `<audio-graph>/{GraphCore,StandardNodes,Generator}`, the document model in `Frontend`, `Runtime/SignalProcessing`, `Runtime/Synthesis`, DSP parts of `AudioMixer` | ~200k (port ~90k) | Ogg/Vorbis (BSD) if decoding is ported (prefer host PCM); ISPC | AudioMixer, Audio Random Container; no graph audio | High | core | L | **1** |
| 12 | **Audio modulation, analysis, gameplay audio** (`audiomod`) | `Runtime/AudioModulation`, `AudioSynesthesia`, `AudioGameplayVolume`, `Soundscape`, `AudioMotorSim`, `WaveTable`, `Experimental/Subsonic` | ~40k | none | mixer snapshots; `GetSpectrumData` | High | 3 | M | 2 |
| 27 | **Interactive music**: MIDI, music clock, beat sync (Harmonix-style) (`music`) | `Runtime/Harmonix` (Midi, Dsp, UE audio graph nodes), `MusicEnvironment` | ~70k | **smbPitchShift never ported** | nothing | High | 3 | L | 3 |

### 4.5 Animation (beyond the tracks in progress)

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 10 | **Facial rig evaluation** (RigLogic-style, DNA format) (`facerig`) | `Animation/RigLogic` (RigLogicLib is a standalone C++ library), `DNACalib`; later `GeneSplicer` | ~90k | DNA files from MetaHuman Creator are under the MetaHuman licence (check before supporting them); trademark | nothing | High | anim core | M | 2 |
| 14 | **Animation helpers**: chooser tables, contextual (paired) animation, animation budget (`animx`) | `Plugins/Chooser`, `Experimental/Animation/ContextualAnimation`, `Runtime/AnimationBudgetAllocator` | ~25k | none | nothing | High | motion matching track | M | 2 |
| 32 | **Rigging graph VM** (Control Rig-style) (`rigvm`) | `Runtime/RigVM` (+ the compiler in `RigVMDeveloper`), `Animation/ControlRig` rig units | ~455k (+100k compiler) | none | Animation Rigging (constraints) | Med (VM is portable; authoring is not) | anim core | XL | 4 |
| 42 | **Animation graph runtime** (blend spaces, montages, sync groups; UAF-style) (`animgraph`) | `Runtime/AnimGraphRuntime`, `Engine/Private/Animation`, `Experimental/UAF/*` | ~300k | Eigen (AnimGraphRuntime) | Animator / Playables | Med | anim core | XL | 4 |
| 51 | **Live link** (mocap streaming) (`livelink`) | `Animation/LiveLink` runtime | ~29k | none | Live Capture package | Med | anim core | M | 5 |

### 4.6 Gameplay, AI and networking

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 5 | **Character movement + network prediction** (Mover-style) (`move`) | `Experimental/Mover`, `Runtime/NetworkPrediction` (+Extras); `ChaosMover` later | ~85k | none | CharacterController; prediction only in Netcode for Entities | Med–High (collision queries go through the host) | core; 1 optional | L | **1** |
| 11 | **Environment queries + perception** (EQS-style) (`envq`) | `AIModule` EnvironmentQuery and Perception | ~23k | none | nothing (Behavior package is a behaviour tree only) | High | `sobj` tags | M | 2 |
| 15 | **Gameplay adjuncts**: world conditions, targeting, interactions (`gplay`) | `Runtime/WorldConditions`, `Experimental/GameplayTargetingSystem`, `Runtime/GameplayInteractions`, `GameplayBehaviors`, `PropertyBindingUtils` | ~20k | none | nothing | High | ability system, `sobj`, `hsm` | M | 2 |
| 26 | **Crowds + lane graph** (Mass-style) (`crowd`) | `Runtime/ZoneGraph` (+Annotations), `AI/MassCrowd`, `AI/MassAI`, `Runtime/MassGameplay` (LOD, representation), `InstancedActors`; `MassEntity` only as reference | ~150k (port ~70k) | none | Entities (ECS) but no crowd/lane layer | Med | `sobj`, `hsm`, 41 | XL | 3 |
| 28 | **Dialogue / conversation** (`dialog`) | `Experimental/CommonConversation` | ~9k | none | nothing | High | `hsm` | S–M | 3 |
| 34 | **Gameplay cameras** (`camera`) | `Cameras/GameplayCameras`, `Cameras/EngineCameras` (shakes), `Engine/Private/Camera` | ~80k | none | Cinemachine | High | core | L | 4 |
| 35 | **UI flow** (Common UI-style: activatable stacks, input routing, platform glyphs) (`uiflow`) | `Runtime/CommonUI` (logic only), `CommonInput` | ~34k | none | UI Toolkit (no flow layer) | Low (rewrite onto UI Toolkit) | 36 | L | 4 |
| 36 | **Input mapping** (Enhanced Input-style) (`input`) | `Plugins/EnhancedInput` | ~17k | none | Input System | High | core | M | 4 |
| 37 | **Cinematics** (Sequencer-style evaluation) (`cine`) | `Runtime/MovieScene`, `MovieSceneTracks`, `LevelSequence`, `Experimental/MovieSceneAnimMixer` | ~250k | none | Timeline | Med | core | XL | 4 |
| 41 | **Navigation extras**: tile streaming, nav links, path following, avoidance (`nav`) | `Runtime/NavigationSystem`, `Navmesh` (Recast/Detour: use upstream zlib, don't port), `NavCorridor`, AIModule navigation | ~100k | Recast/Detour (zlib) | AI Navigation (also Recast-based) | High | core | L | 4 |
| 43 | **Replication** (Iris-style) + relevancy graph (`repl`) | `Runtime/Net/Iris`, `Net/Core`, `Plugins/Runtime/ReplicationGraph`, `MultiServerReplication` | ~165k | none | Netcode for GameObjects / for Entities | Med | core | XL | 5 |
| 47 | **Behaviour trees** (`btree`) | `AIModule` BehaviorTree | ~27k | none | Behavior package | High | `hsm` | M | 5 |
| 48 | **Game features / modular gameplay / data registry** (`features`) | `Runtime/GameFeatures`, `ModularGameplay`, `DataRegistry` | ~35k | none | Addressables | Low (asset-manager bound) | core | M | 5 |
| 49 | **Learning agents** (RL for gameplay agents; not generative) (`learn`) | `Experimental/LearningAgents`, `LearningCore` | ~80k | training side needs PyTorch (BSD) | ML-Agents | Med | core | L | 5 |

### 4.7 VFX, cinematics tools and virtual production

| # | System (id) | UE 5.9 runtime source | UE lines | Third-party / legal | Unity today | ABI fit | Depends on | Effort | Wave |
|---|---|---|---|---|---|---|---|---|---|
| 31 | **VFX runtime** (like UE particle effects: CPU VM + GPU sim, data channels, sim stages) (`vfx`) | `FX/<particles>` (runtime + shaders), `Runtime/VectorVM` | ~350k | none | VFX Graph, Shuriken | Low–Med (scripts are compiled by the editor; we need our own authoring → bytecode path) | core | XL | 4 |
| 52 | **Virtual production group**: cluster display, DMX, remote control, virtual camera, compositing, motion design (cloner, 3D text) | `Runtime/nDisplay`, `VirtualProduction/*`, `Compositing/*` | ~600k | proprietary SDKs in nDisplay (Domeprojection, EasyBlend, VIOSO), NDI/AJA/Blackmagic | Live Capture; little else | Low–Med | core | XL | 5 (on request) |
| 53 | **Offline movie render pipeline** | `MovieScene/MovieRenderPipeline` | ~110k | none | Recorder | Low | 37 | L | 5 (on request) |

## 5. Excluded, and why

| Group | Modules (examples) | Why |
|---|---|---|
| **AI-art / generative content tools** (excluded) | `Experimental/Animation/{AnimGen,AnimGenOffline,Kimodo}` (generative motion; Kimodo is a motion-diffusion pose generator), `AnimDatabase` (appears to feed AnimGen; verify), `MetaHuman/MetaHumanAnimator` (Speech2Face, depth generator, ML performance solve), `MetaHuman/MetaHumanCharacter` + `MetaHumanCoreTechLib`/`CalibrationProcessing` (character creator and capture solve; OpenCV, Eigen), `Experimental/{AIAssistant,ModelContextProtocol,SemanticSearch,ToolsetRegistry,Toolsets/*}` (AI-agent tooling), Composite's RF-DETR segmentation pass, `NeuralRendering` (neural post-process) | Generative or AI content creation |
| **ML inference frameworks Unity already has** | `NNE`, `NNERuntime*` (ONNX Runtime and its ~70 bundled licences, IREE), `NNEDenoiser`, `MLAdapter` (OpenAI Gym RPC) | Unity Inference Engine covers it; the ML deformer track uses that |
| **Engine foundation** | `Core`, `CoreUObject`, `Engine` (as a framework), `RenderCore`, `RHI*`, `Projects`, `AssetRegistry`, `PakFile`, `IoStore`, `TraceLog`, `AutoRTFM` | Replaced by `ages_core` and the host engine |
| **Platform layers** | `D3D11/12RHI`, `VulkanRHI`, `MetalRHI`, `OpenGLDrv`, `ApplicationCore`, `Launch`, `Android/Apple/Windows/Microsoft/GDK*`, `OpenXR`, `AR/*`, `Online*`, `Sockets`, `HTTP*`, `WebSockets`, `XMPP`, `PixelStreaming*` (WebRTC) | Platform/RHI code; platform SDKs (Steam, EOS, GDK under NDA) are used directly from Unity |
| **UI framework** | `Slate`, `SlateCore`, `UMG`, `ModelViewViewModel`, `WebBrowser` | A second retained-mode UI needs its own renderer; UI Toolkit has runtime binding. Common UI's logic is row 35 |
| **Scripting language** | `VerseCompiler`, `Solaris/uLangCore`, VerseVM in `CoreUObject` | Language runtime, not a game system; JavaScriptCore-derived (LGPL parts) |
| **Media and codecs** | `Media*`, `Electra*`, `BinkMedia`, `AVCodecs`, `HardwareEncoders`, `ImgMedia`, `MP4Utilities` | Bink is RAD-restricted; H.264/HEVC/AAC patent pools; Unity VideoPlayer |
| **Importers and pipeline** | `Interchange` (uFBX MIT), `USDCore`/`USDImporter`, `Datasmith*`, `CADKernel`, `AlembicImporter`, `GLTFExporter`, `MDLImporter`, `AxFImporter`, `PSDImporter`, `SVGImporter` | Asset pipeline; Unity has importers, USD, Alembic and Asset Transformer |
| **Editor-only UX** | every `*Editor*` module, `MeshModelingToolset`, `InteractiveToolsFramework`, `ScriptableToolsFramework`, `MeshPainting`, `GPULightmass` (Unity has a GPU lightmapper), `SkeletalReduction` (Unity mesh LOD), `ChaosVD`, `RewindDebugger`, `Fab`, `Bridge`, `LoreCore`/`LoreSourceControl`, `Doodle`, `GraphDsl`, `AdvancedRenamer`, `SequenceNavigator`, `Takes`, Dataflow editor graphs | Not a runtime library. Algorithms we need come through rows 2, 6 and 16 |
| **Deprecated or superseded** | `Cascade` (→ VFX), `ApexDestruction` (stub), `Paper2D` (Unity 2D is ahead), `GeometryCache` (Unity Alembic), `ProceduralMeshComponent` (Unity Mesh API), GPU skinning (Microsoft agreement) | Nothing worth porting |
| **Upstream libraries** | `ResonanceAudio` (Apache-2.0), Steam Audio, Recast/Detour, ACL, OpenCV, SQLite | Use the upstream library directly; Epic's glue adds nothing |

## 6. Waves

Order inside a wave is priority. Each wave can start when its dependencies' first milestones land; systems in one wave can be worked on in parallel.

| Wave | # | System | Effort | Top risk |
|---|---|---|---|---|
| **1** (start now) | 1 | Physics core (`phys`) | XL | Chaos calls `ParallelFor` deep inside the solver, but ARCHITECTURE §4 says libraries own no threads: needs an ABI decision (runtime host `parallel_for`, or staged RANGE phases) |
| | 2 | Geometry processing (`geom`) | L (subset) | Scope creep (420k lines); Eigen/fTetWild MPL decision |
| | 3 | Procedural audio graph + DSP (`audiograph`) | L | Runs on Unity's audio thread: allocation-free blocks and hot-swap at a block boundary; authoring (the document model) is half the work |
| | 4 | Sky, atmosphere, clouds, fog (`sky`) | M–L | URP RenderGraph integration and mobile/low-end cost of the LUT and froxel passes |
| | 5 | Character movement + prediction (`move`) | L | The movement loop needs synchronous sweeps; Unity queries are main-thread only, so either RANGE-unfriendly host callbacks or our own `phys` query world |
| **2** | 6 | Cloth (`cloth`) | L | NVIDIA PBD/XPBD patent family (FTO); skinned-mesh write-back cost |
| | 7 | Vehicles (`vehicle`) | M | Feel parity on Unity rigid bodies vs `phys` |
| | 8 | Gaussian splats (`splat`) | M | GPU sort cost in URP; 3DGS patent filings |
| | 9 | Customizable characters (`custom`) | XL | Also needs the offline compiler (`MutableTools`), not just the runtime |
| | 10 | Facial rig evaluation (`facerig`) | M | Usable DNA content: MetaHuman licence terms |
| | 11 | Environment queries + perception (`envq`) | M | Batching host raycasts per query item |
| | 12 | Audio modulation, analysis, gameplay audio (`audiomod`) | M | Depends on row 3's audio-thread model |
| | 13 | Celestial ephemeris + day cycle (`ephem`) | M | Low value alone; ship with `sky` |
| | 14 | Animation helpers (`animx`) | M | Overlap with the motion matching track |
| | 15 | Gameplay adjuncts (`gplay`) | M | Waits for the ability system's API |
| **3** | 16 | Destruction (`destruct`) | XL | Instanced rendering of thousands of pieces in URP; fracture authoring without UE's editor |
| | 17 | Physics-driven animation (`physanim`) | L | Two-way coupling with Unity's Animator timing |
| | 18 | Hair strands (`hair`) | XL | UE simulates hair through its VFX system; we port the solver kernels into `hair` directly |
| | 19 | Landscape / terrain (`terrain`) | XL | Most of UE's landscape is editor code; the runtime alone isn't a product |
| | 20 | Water + buoyancy (`water`) | L | Water bodies edit the landscape in UE (editor-side) |
| | 21 | Wind + vegetation (`wind`) | M | Never touch SpeedTree wind code |
| | 22 | Distance fields (`sdf`) | L | Embree-based baking; GPU memory for the global SDF |
| | 23 | Screen-space lighting (`sslight`) | M | Overlap with URP's SSAO |
| | 24 | Runtime virtual texturing (`vt`) | L | Shares `pagepool` with world streaming and VSM |
| | 25 | Mesh deformer graph (`deform`) | L | Needs our own graph → HLSL compiler |
| | 26 | Crowds + lane graph (`crowd`) | XL | Must not duplicate DOTS: port lanes, LOD and representation, not the ECS |
| | 27 | Interactive music (`music`) | L | smbPitchShift excluded; needs replacement |
| | 28 | Dialogue (`dialog`) | S–M | Small; low risk |
| **4** | 29 | Dynamic GI (`gi`) | XL | Deep renderer coupling (surface cache, cards, SDF traces); patents |
| | 30 | Many lights (`manylight`) | L | Needs ray tracing or SDF traces in URP |
| | 31 | VFX runtime (`vfx`) | XL | No portable authoring; scripts compile in UE's editor |
| | 32 | Rigging graph VM (`rigvm`) | XL | Graph compiler is developer code; authoring can't be ported |
| | 33 | Soft bodies (`flesh`) | L | FEM cost; tet meshing depends on fTetWild (MPL) |
| | 34 | Gameplay cameras (`camera`) | L | Cinemachine overlap |
| | 35 | UI flow (`uiflow`) | L | Rewrite, not a port |
| | 36 | Input mapping (`input`) | M | Input System overlap |
| | 37 | Cinematics (`cine`) | XL | Timeline overlap; bindings to scene objects |
| | 38 | Volumetrics (`volume`) | L | Sparse volume streaming |
| | 39 | Post-processing extras (`post`) | M–L | FXAA and motion-blur files excluded |
| | 40 | Texture graph (`texgraph`) | L | Authoring UI |
| | 41 | Navigation extras (`nav`) | L | AI Navigation overlap |
| | 42 | Animation graph runtime (`animgraph`) | XL | Animator overlap; UAF is still experimental in 5.9 |
| **5** (on request) | 43–53 | Replication, layered materials, path tracer, temporal upscaler, behaviour trees, game features, learning agents, point clouds, live link, virtual production group, movie render pipeline | M–XL | Unity has it, or poor fit, or low value for Unity game developers |

**Dependency spine:** core → `phys` (M1: maths, geometry, collision) → `cloth`, `vehicle` → `phys` (M2: rigid solver) → `destruct`, `physanim`, `flesh`, `water` buoyancy. `geom` → `destruct` fracture, `sdf`, PCG geometry nodes, `custom`. `audiograph` → `audiomod`, `music`. `sky` → `ephem`, `volume`. `sdf` → `gi`, `manylight`. Anim core (retargeting track) → `facerig`, `animx`, `physanim`, `hair`, `deform`, `rigvm`, `animgraph`.

## 7. Open decisions

1. **Eigen and fTetWild (MPL-2.0):** allow them unmodified in `third_party/`, or require replacements? Wave 1 `phys` and `geom` need the answer early.
2. **Runtime threading for physics** (and later destruction, cloth): allow a host `parallel_for` during MAIN calls, or insist on RANGE phases? This is a core ABI change.
3. **Patents:** the EULA gives no express patent licence. Widen the freedom-to-operate check to the techniques flagged above (PBD/XPBD cloth, 3DGS, surface-cache GI, stochastic many-lights, FEM flesh).
4. **Wave 5 and the virtual production group:** port on request only, or drop?
5. **Physics coexistence in Unity:** `phys` runs as a second physics world next to PhysX (bodies authored with our own components), rather than replacing PhysX. Confirm.

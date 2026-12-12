# AGES Asset Fetch

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Window > AGES > Asset Fetch > Asset Browser. One window for every place assets come from, and an automatic setup that turns each download into something ready to place in a scene.

## Sources

| Source | What works | Account |
|---|---|---|
| **Poly Haven** | Models (FBX), surfaces and HDRIs, all CC0. Real sizes are read from the listing. Files are checked against the listed MD5. | None. Requests carry the User-Agent the API asks for. The API terms ask products built on the live API to credit Poly Haven; the credits file does that. Check https://polyhaven.com/our-api before using the live API in a commercial tool of your own. |
| **ambientCG** | Surfaces, HDRIs and 3D models, all CC0, from the public v2 API (frozen, still served; v3 needs a Patreon-linked token and is not used). | None. |
| **Sketchfab** | Search is public (CC0, CC-BY or any downloadable licence). Download uses Data API v3 `/models/{uid}/download` and gives the glTF archive. It works only for models your account may download: your own, purchased, or downloadable by licence. Links expire after about five minutes and are used at once. | Your own token (Sketchfab > Settings > Password & API, or an OAuth access token sent as Bearer). **Without a token the download is skipped with a message; nothing is requested.** |
| **Downloads (Fab, Megascans)** | Fab has no public API and its terms do not allow automating the signed-in site, so you download in your browser as usual and this tool watches the folder. Off until you turn it on; it only looks at files saved afterwards, waits until a file stops growing, and imports zips, FBX, GLB, OBJ and textures. Megascans exports (`xdkvbfcs_4K_Albedo.jpg`, the `.json` next to them) get the Fab licence; other files get the licence you choose (default Unknown, so the Credits window asks). Megascans surfaces are packed into one URP material. | None. Nothing is read from your Epic or Fab account. |
| **Unity Asset Store** | Unity has no scripting call that lists My Assets. Download in the Package Manager as usual; the downloaded `.unitypackage` files are listed here from the Package Manager cache and imported without a dialog, with a licence record (Asset Store EULA, publisher as author). | The Package Manager's own. |

Tokens are stored in this user's editor preferences on this PC. They are never written to the project, to a file in the repository, or to a log, and are sent only to the API that issued them (the signed download link gets no Authorization header).

## What the setup does

Press **Download and set up** (or Assets > AGES > Asset Fetch > Set Up Selected Folder for files you copied in yourself). Everything goes into `Assets/AGES/Asset Library/<Name>/`: `Source` (downloaded files), `Materials`, `Meshes`, `Generated` (packed maps) and the prefab.

1. **Import**: FBX and OBJ import with their own materials, cameras and lights off. glTF and GLB (what Sketchfab delivers) are read by Unity's glTFast package, which this package depends on, so they work out of the box. The imported glTF materials are rebuilt as URP Lit: the glTF metal-roughness map is repacked into the mask map, and double-sided and alpha-cutout settings are kept. glTF files are in meters by definition; if an author exported another unit, set a size override in Setup. Poly Haven models are fetched as FBX; the fetch option `PreferGltf` takes its glTF (with the .bin and textures) instead.
2. **Real-world scale**, worked out in this order: the size the source states; else the size that is plausible for the asset's name (about 50 everyday things such as lantern, chair, door, car, tree and house have a size range; tags are not used because a chair is often tagged "house") or, without a name match, for its category. When the file's size is clearly outside that range the scale snaps by powers of ten (×0.01, ×0.1, ×10, ×100, ×1000; inches are the last choice), and the unit the file itself names (an FBX unit, or `unit` in glTF extras) is used first when it fits. A size that is only a little off, such as a big chair, is left alone. A size that no factor fixes is left as it is and flagged. The chosen scale and the reason are saved on the prefab's Asset Info: its Scale section shows the file's size, the final size and the reason, with one-click buttons (×100, ×10, ÷10, ÷100) that set the asset up again at the new size, a **Largest side (m)** field with Set for an exact size (kept on Asset Info as `statedSizeMeters`), and Automatic to go back to the detected scale. Two-word names are checked first (street lamp, lamp post, electricity pole, traffic light, flag pole, desk lamp...), tall outdoor things such as poles have their own ranges, and indoor-only names such as "lamp" are not used for environment or vehicle assets, so a 3.9 m street lamp keeps its size.
3. **Bottom pivot**: the prefab root sits at the centre of the bottom.
4. **URP Lit materials** from the texture files, found by name (ambientCG, Poly Haven, Megascans and glTF naming). Roughness, metal and occlusion are packed into one mask map (R metal, G occlusion, A smoothness); DirectX normal maps are flipped to OpenGL; opacity maps become the colour map's alpha with alpha clip. **Two-sided** is set for foliage and fabric names and anything with an opacity map.
5. **LODs**: models with at least 600 triangles get LOD1 (about half) and LOD2 (about a fifth) by vertex clustering, in a LOD group. A model that already has `_LOD0`, `_LOD1` ... nodes uses them, whatever its size. Separate files per level (`name_LOD0.glb`, `name_LOD1.glb`, `name-lod2.fbx` ...) are set up as one model: LOD0 is scaled and pivoted, the other files are placed with it and become its LOD levels, and size, colliders and mass come from LOD0 alone. **Virtual geometry**: with the Virtual Geometry package, large static models (20000 triangles or more, environment category) get its import option instead of LODs. Off, Auto and Always are available; Auto keeps a model's own LODs (files or nodes) and only Always turns virtual geometry on for such a model.
6. **Colliders**: a box when the shape fills 70% of its box, a convex mesh collider from 45%, otherwise a **decomposition** into at most 10 boxes found by voxelising the mesh. Environment models get a (simplified) mesh collider. Characters get a capsule.
7. **Mass**: from the mesh volume (closed meshes) or a material-based estimate, times a density found from the name and tags (wood 600, metal 7800 ...). Props, tools and vehicles get a Rigidbody.
8. **Category**: prop, environment, tool, character or vehicle, from the name, tags and size. It becomes a Unity tag (created if missing) and is stored in an `AgesAssetInfo` component with the source, real size and mass.
9. **Prefab, licence record, credits**: the licence record is made first and the credits files are rewritten.

Every step can be turned off in the **Setup** section of the window; the options are saved per user.

## The browser

* **Project library**: thumbnails of everything set up, with search, a licence chip, and Add to scene (double-click a prefab).
* Online sources: search with Enter, pages of 24, licence chips (green, yellow credit needed, red not allowed in a paid game).
* **Accounts and terms**: the Sketchfab token and a link to each source's terms.

## Batch

```
Unity -batchmode -projectPath <project> -executeMethod Ages.AssetFetch.EditorTools.AssetFetchBatch.RunLive
```

downloads CC0 assets from the real sources, sets them up and prints `AGES-PASS` / `AGES-FAIL` lines. `AssetFetchBatch.Audit` runs the editor audit for this package and Credits.

## Limits

* glTF and GLB are covered by tests with a generated GLB, and a live run imported a Poly Haven glTF and the CC0 WaterBottle, BoomBox and Lantern GLB models from the Khronos glTF sample assets. The Khronos Lantern is authored in centimeters and is fixed automatically (×0.01, because 25.7 m is no lantern), and the BoomBox (0.02 m in the file) is scaled ×10.
* LODs use vertex clustering: fine for distant levels, rough up close. Use virtual geometry or your own LODs for hero assets.
* Mass is an estimate. Check anything that matters for gameplay.
* The unit check cannot tell a 10 cm tool from a 10 m one; stated real sizes (Poly Haven, ambientCG models) are used whenever the source gives them.

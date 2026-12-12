# AGES Custom Characters

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

> **Experimental.** The graph editor, the `.agchar` importer, the compiler and the Character Preview are not
> written yet, so steps 1 to 3 below do not work. The runtime component, its Inspector and the debugger window are built and tested.

1. **Create > AGES > Custom Characters > Character Graph** makes an `.agchar` asset.
2. Add an Object node, Component, LOD and Surface nodes, then meshes, images and parameters.
3. Saving the graph compiles it; the imported main object is a Character Model.
4. **GameObject > AGES > Custom Characters > Custom Character**, assign the model, and change parameters in the Inspector.

Meshes and textures used by a graph need **Read/Write** enabled.
**Window > AGES > Custom Characters > Character Debugger** shows the library state, builds and their timings.

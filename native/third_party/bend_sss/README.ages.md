# Bend Studio screen-space shadows

Copyright 2023 Sony Interactive Entertainment, Apache License 2.0 (`LICENSE`).

Nothing is vendored here. AGES ported the technique from the copy shipped in Unreal Engine 5.9
(`Engine/Source/Runtime/Renderer/Private/Shadows/bend_sss_cpu.h`), so the modified file lives with
the other derived code: `native/systems/sslight/epic/sslight_shadows_bend.c`, which keeps Sony's
notice and says what changed. The shader half (`bend_sss_gpu.ush`) is not ported yet.

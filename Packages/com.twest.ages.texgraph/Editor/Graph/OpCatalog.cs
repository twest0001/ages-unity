// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;

namespace Ages.Texgraph.Editor
{
    /// <summary>The catalogue of the loaded library, loaded once per domain (a hot swap reloads the domain).</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal static class OpCatalog
    {
        static Dictionary<string, TextureGraphOp> s_Ops;

        public static Dictionary<string, TextureGraphOp> Current => s_Ops ??= TextureGraphCatalogue.Load();

        /// <summary>Forget the catalogue so the next use loads it from the library again.</summary>
        public static void Reset() => s_Ops = null;
    }
}

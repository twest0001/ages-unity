// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>
    /// Registers a cooked blob under a throwaway id, reads the library's diagnostics and
    /// unregisters it, so worlds running in the editor are not touched.
    /// </summary>
    internal static class NativeValidation
    {
        const ulong ProbeId = 0xA6E5_0000_0000_0001UL;

        public static List<CookIssue> Diagnose(CookResult cooked, Hash128[] nodeIds)
        {
            var issues = new List<CookIssue>();
            try
            {
                foreach (var sub in cooked.Subgraphs) sub.Register();
                PcgSystem.RegisterAsset(ProbeId, cooked.Blob);
                try
                {
                    foreach (var d in PcgSystem.Diagnostics(ProbeId))
                        issues.Add(new CookIssue
                        {
                            Error = d.error,
                            NodeId = d.nodeIndex >= 0 && d.nodeIndex < nodeIds.Length ? nodeIds[d.nodeIndex] : default,
                            Message = d.message,
                        });
                }
                finally { PcgSystem.UnregisterAsset(ProbeId); }
            }
            catch (Exception e)
            {
                issues.Add(new CookIssue { Error = false, Message = "The library could not check this graph: " + e.Message });
            }
            return issues;
        }
    }
}

// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/DeformerGraph/Source/OptimusCore/Private/DataInterfaces/
//           OptimusDataInterfaceSkinWeightsAsVertexMask.cpp (selected bone expansion)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Changes: over a Unity bone list, which need not be ordered parent before
// child, so the flood runs in depth order.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Deform
{
    static class DeformBoneSelection
    {
        /// <summary>The named bones plus levels of parents and of children around them.</summary>
        public static ushort[] Select(Transform[] bones, string[] names, int towardsRoot, int towardsLeaf)
        {
            int count = bones.Length;
            var indexOf = new Dictionary<Transform, int>();
            for (int i = 0; i < count; i++)
                if (bones[i] != null) indexOf[bones[i]] = i;

            var parents = new int[count];
            for (int i = 0; i < count; i++)
            {
                parents[i] = -1;
                if (bones[i] == null) continue;
                for (var t = bones[i].parent; t != null; t = t.parent)
                    if (indexOf.TryGetValue(t, out var p))
                    {
                        parents[i] = p;
                        break;
                    }
            }
            var depth = new int[count];
            var order = new int[count];
            for (int i = 0; i < count; i++)
            {
                order[i] = i;
                for (int p = parents[i]; p >= 0; p = parents[p]) depth[i]++;
            }
            Array.Sort(depth, order);

            // Negative distance: towards the root. Positive: towards the leaves.
            var distance = new int?[count];
            foreach (var name in names)
            {
                int index = Array.FindIndex(bones, b => b != null && b.name == name);
                for (int d = 0; index >= 0 && -d <= towardsRoot; d--, index = parents[index])
                {
                    // The rest of this chain was reached from a closer seed bone.
                    if (distance[index] is int seen && seen <= d) break;
                    distance[index] = d;
                }
            }
            foreach (int i in order)
            {
                if (distance[i].HasValue || parents[i] < 0 || !(distance[parents[i]] is int up)) continue;
                if (up < 0 ? -up < towardsRoot : up < towardsLeaf) distance[i] = up < 0 ? up - 1 : up + 1;
            }

            var selected = new List<ushort>();
            for (int i = 0; i < count; i++)
                if (distance[i].HasValue) selected.Add((ushort)i);
            return selected.ToArray();
        }
    }
}

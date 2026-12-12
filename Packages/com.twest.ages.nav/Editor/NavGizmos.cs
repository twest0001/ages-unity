// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using UnityEditor;
using UnityEngine;

namespace Ages.Nav.Editor
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    static class NavGizmos
    {
        static readonly Color s_Mesh = new Color(0.2f, 0.6f, 0.9f, 0.9f);

        [DrawGizmo(GizmoType.Selected | GizmoType.NonSelected)]
        static unsafe void World(NavWorld world, GizmoType type)
        {
            // Tiles exist only while the native world does (Play Mode, or during a bake).
            if (!world.IsCreated || !NavWorld.System.IsAttached) return;
            var info = world.Info;
            if (info.tile_count == 0) return;
            using var tiles = new NativeArray<AgesNavTileInfo>((int)info.tile_count, Allocator.Temp);
            uint count = 0;
            if (NavWorld.System.Api.tiles_read(NavWorld.System.Context, world.Handle, 0, AgesCore.View(tiles), &count) < 0) return;
            Gizmos.color = s_Mesh;
            for (int i = 0; i < count && i < tiles.Length; i++) Tile(world, tiles[i].coord);
        }

        static unsafe void Tile(NavWorld world, AgesNavTileCoord coord)
        {
            var api = NavWorld.System.Api;
            var emptyV = new AgesView { stride = (uint)sizeof(AgesVec3) };
            var emptyT = new AgesView { stride = (uint)sizeof(AgesNavTriangle) };
            uint vertexCount = 0, triangleCount = 0;
            api.tile_read_mesh(NavWorld.System.Context, world.Handle, &coord, emptyV, emptyT, &vertexCount, &triangleCount);
            if (vertexCount == 0 || triangleCount == 0) return;
            using var vertices = new NativeArray<AgesVec3>((int)vertexCount, Allocator.Temp);
            using var triangles = new NativeArray<AgesNavTriangle>((int)triangleCount, Allocator.Temp);
            if (api.tile_read_mesh(NavWorld.System.Context, world.Handle, &coord, AgesCore.View(vertices),
                    AgesCore.View(triangles), &vertexCount, &triangleCount) < 0)
                return;
            for (int i = 0; i < triangles.Length; i++)
            {
                var t = triangles[i];
                Vector3 a = V(vertices[(int)t.v0]), b = V(vertices[(int)t.v1]), c = V(vertices[(int)t.v2]);
                Gizmos.DrawLine(a, b);
                Gizmos.DrawLine(b, c);
                Gizmos.DrawLine(c, a);
            }
        }

        static Vector3 V(AgesVec3 v) => new Vector3(v.x, v.y + 0.02f, v.z);

        [DrawGizmo(GizmoType.Selected | GizmoType.NonSelected)]
        static void Link(NavLink link, GizmoType type)
        {
            Vector3 a = link.transform.TransformPoint(link.start), b = link.transform.TransformPoint(link.end);
            Gizmos.color = link.smart ? Color.magenta : Color.yellow;
            Gizmos.DrawWireSphere(a, link.radius);
            Gizmos.DrawWireSphere(b, link.radius);
            var previous = a;
            for (int i = 1; i <= 12; i++)
            {
                float s = i / 12f;
                var p = Vector3.Lerp(a, b, s) + Vector3.up * (Vector3.Distance(a, b) * s * (1f - s));
                Gizmos.DrawLine(previous, p);
                previous = p;
            }
        }

        [DrawGizmo(GizmoType.Selected)]
        static void Volume(NavVolume volume, GizmoType type)
        {
            Gizmos.matrix = volume.transform.localToWorldMatrix;
            Gizmos.color = volume.AreaId == 0 ? Color.red : Color.cyan;
            Gizmos.DrawWireCube(volume.center, volume.size);
            Gizmos.matrix = Matrix4x4.identity;
        }

        static readonly List<Vector3> s_Path = new List<Vector3>();

        [DrawGizmo(GizmoType.Selected)]
        static void Agent(NavAgent agent, GizmoType type)
        {
            Gizmos.color = Color.green;
            Gizmos.DrawRay(agent.Position, agent.DesiredVelocity);
            if (!Application.isPlaying) return;
            agent.ReadPath(s_Path);
            var previous = agent.Position;
            foreach (var p in s_Path)
            {
                Gizmos.DrawLine(previous, p);
                previous = p;
            }
        }
    }
}

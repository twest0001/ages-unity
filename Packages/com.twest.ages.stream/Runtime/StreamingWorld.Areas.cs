// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Threading;
using Unity.Collections;
using UnityEngine;

namespace Ages.Stream
{
    /// <summary>
    /// A temporary source: keeps the cells around a point wanted until disposed.
    /// For preloading a teleport destination.
    /// </summary>
    public sealed class StreamingArea : IDisposable
    {
        public readonly Vector3 Position;
        public readonly float Radius;
        internal readonly ulong Id;
        internal readonly int Since;
        readonly StreamingWorld _world;

        internal StreamingArea(StreamingWorld world, Vector3 position, float radius, ulong id, int since)
        {
            _world = world;
            Position = position;
            Radius = radius;
            Id = id;
            Since = since;
        }

        /// <summary>True once every cell here that should be in is in.</summary>
        public bool IsReady => _world.IsAreaReady(this);

        public void Dispose() => _world.Release(this);
    }

    public sealed partial class StreamingWorld
    {
        [NonSerialized] readonly List<StreamingArea> _areas = new List<StreamingArea>();
        static ulong s_NextArea;

        public StreamingArea RequestArea(Vector3 position, float radius)
        {
            if (!IsCreated) throw new InvalidOperationException("the streaming world has not been created");
            // The high bits keep these ids apart from entity ids.
            var area = new StreamingArea(this, position, radius, 0xA5EA000000000000UL | ++s_NextArea, _ticks);
            _areas.Add(area);
            return area;
        }

        /// <summary>
        /// Completes when the cells within `radius` of `position` that their layers
        /// allow are loaded and active. Needs the world to keep ticking.
        /// </summary>
        public async Awaitable WaitUntilLoaded(Vector3 position, float radius, CancellationToken cancel = default)
        {
            using var area = RequestArea(position, radius);
            while (!area.IsReady) await Awaitable.NextFrameAsync(cancel);
        }

        internal void Release(StreamingArea area) => _areas.Remove(area);

        internal bool IsAreaReady(StreamingArea area)
        {
            if (!IsCreated) throw new InvalidOperationException("the streaming world was destroyed while waiting");
            if (_ticks <= area.Since) return false; // not queried yet
            using var cells = new NativeArray<AgesStreamCellRuntime>(layout.cells.Count, Allocator.Temp);
            ReadCells(cells);
            float r2 = area.Radius * area.Radius;
            for (int i = 0; i < cells.Length; i++)
            {
                if (cells[i].current >= cells[i].wanted) continue;
                var entry = layout.cells[i];
                var bounds = entry.bounds;
                if (bounds.size == Vector3.zero)
                {
                    if (cells[i].distance <= area.Radius) return false;
                    continue;
                }
                var point = area.Position;
                if ((entry.flags & AgesStreamH.AGES_STREAM_CELL_2D) != 0) point.y = bounds.center.y;
                if (bounds.SqrDistance(point) <= r2) return false;
            }
            return true;
        }
    }
}

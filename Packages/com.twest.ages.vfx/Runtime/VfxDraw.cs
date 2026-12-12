// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Vfx
{
    /// <summary>batch_simulate (RANGE) over fixed slot ranges. Range i writes from slot
    /// i * Slots, so the output has gaps until the caller closes them.</summary>
    [BurstCompile]
    unsafe struct VfxSimulateJob : IJobParallelFor
    {
        public const int Slots = 1024;

        public AgesVfxWorld World;
        public uint Batch;
        public int Count;
        [NativeDisableUnsafePtrRestriction] public AgesVfxParticle* Out;
        [NativeDisableParallelForRestriction] public NativeArray<int> Written; // or a negative ages_result

        public void Execute(int range)
        {
            int begin = range * Slots;
            int count = Math.Min(Slots, Count - begin);
            var view = new AgesView { data = Out + begin, count = (ulong)count, stride = 96 };
            uint written = 0;
            ref var slot = ref VfxShared.Slot.Data;
            int r = slot.api.batch_simulate(slot.ctx, World, Batch, (uint)begin, (uint)count, &view, &written);
            Written[range] = r < 0 ? r : (int)written;
        }
    }

    /// <summary>
    /// Fills particle buffers (compute for GPU batches, the library for CPU batches) and
    /// submits one indirect or instanced draw per batch.
    /// </summary>
    sealed unsafe class VfxDraw : IDisposable
    {
        const int ParticleStride = 96;
        static readonly int Particles = Shader.PropertyToID("_AgesVfxParticles");
        static readonly int First = Shader.PropertyToID("_AgesVfxFirst");
        static readonly int Facing = Shader.PropertyToID("_AgesVfxFacing");
        static readonly int FacingAxis = Shader.PropertyToID("_AgesVfxFacingAxis");
        static readonly int Stretch = Shader.PropertyToID("_AgesVfxStretch");
        static readonly int SubImages = Shader.PropertyToID("_AgesVfxSubImages");

        readonly ComputeShader _simulate = Resources.Load<ComputeShader>("AgesVfxSimulate");
        GraphicsBuffer _cpu, _gpu, _groups, _constants, _spriteArgs, _meshArgs;
        NativeArray<AgesVfxParticle> _scratch;
        NativeArray<int> _written;
        Material _spriteDefault, _meshDefault;
        MaterialPropertyBlock[] _blocks = new MaterialPropertyBlock[16];

        static void Ensure(ref GraphicsBuffer buffer, int count, int stride, GraphicsBuffer.Target target)
        {
            count = Math.Max(count, 1);
            if (buffer != null && buffer.count >= count) return;
            buffer?.Dispose();
            buffer = new GraphicsBuffer(target, Mathf.NextPowerOfTwo(count), stride);
        }

        Material Default(uint renderer)
        {
            ref Material m = ref (renderer == (uint)VfxRenderer.Mesh ? ref _meshDefault : ref _spriteDefault);
            if (m == null)
            {
                var shader = Resources.Load<Shader>(renderer == (uint)VfxRenderer.Mesh ? "AgesVfxMesh" : "AgesVfxSprite");
                if (shader != null) m = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
            }
            return m;
        }

        /// <summary>Simulates a CPU batch into _scratch from `first`, packed; returns the count.</summary>
        int Simulate(AgesVfxWorld world, int batch, int first, int slots)
        {
            int ranges = (slots + VfxSimulateJob.Slots - 1) / VfxSimulateJob.Slots;
            AgesCore.Reserve(ref _written, ranges);
            var at = (AgesVfxParticle*)_scratch.GetUnsafePtr() + first;
            var job = new VfxSimulateJob { World = world, Batch = (uint)batch, Count = slots, Out = at, Written = _written };
            if (ranges == 1) job.Execute(0);
            else job.Schedule(ranges, 1).Complete();

            int total = 0;
            for (int i = 0; i < ranges; i++)
            {
                int written = _written[i];
                if (written < 0) AgesCore.Check(written, "batch_simulate");
                if (written <= 0) continue;
                if (total != i * VfxSimulateJob.Slots)
                    UnsafeUtility.MemMove(at + total, at + i * VfxSimulateJob.Slots, written * (long)ParticleStride);
                total += written;
            }
            return total;
        }

        public void Submit(AgesVfxWorld world, NativeArray<AgesVfxBatch> batches,
                           NativeArray<AgesVfxSpawnGroup> groups, NativeArray<AgesVfxBatchConstants> constants,
                           int slotCount)
        {
            Ensure(ref _cpu, slotCount, ParticleStride, GraphicsBuffer.Target.Structured);
            Ensure(ref _gpu, slotCount, ParticleStride, GraphicsBuffer.Target.Structured);
            Ensure(ref _groups, groups.Length, sizeof(AgesVfxSpawnGroup), GraphicsBuffer.Target.Structured);
            Ensure(ref _constants, constants.Length, sizeof(AgesVfxBatchConstants), GraphicsBuffer.Target.Structured);
            Ensure(ref _spriteArgs, batches.Length, GraphicsBuffer.IndirectDrawArgs.size,
                GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured);
            Ensure(ref _meshArgs, batches.Length, GraphicsBuffer.IndirectDrawIndexedArgs.size,
                GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured);
            AgesCore.Reserve(ref _scratch, slotCount);
            _groups.SetData(groups);
            _constants.SetData(constants);
            if (_blocks.Length < batches.Length) Array.Resize(ref _blocks, Mathf.NextPowerOfTwo(batches.Length));

            int first = 0;
            for (int i = 0; i < batches.Length; i++)
            {
                var batch = batches[i];
                int slots = (int)batch.slot_count;
                int at = first;
                first += slots;
                var effect = VfxEffects.Find(batch.effect_id);
                if (effect == null || slots == 0) continue;
                var emitter = effect.cooked.sources[batch.emitter_index];
                var material = emitter.material != null ? emitter.material : Default(batch.renderer);
                if (material == null) continue;
                bool mesh = batch.renderer == (uint)VfxRenderer.Mesh;
                if (mesh && emitter.mesh == null) continue;

                var block = _blocks[i] ??= new MaterialPropertyBlock();
                block.Clear();
                block.SetInt(First, at);
                block.SetInt(Facing, (int)emitter.facing);
                block.SetVector(FacingAxis, emitter.facingAxis.normalized);
                block.SetFloat(Stretch, emitter.velocityStretch);
                block.SetVector(SubImages, new Vector4(emitter.columns, emitter.rows, 0, 0));
                var min = new Vector3(batch.bounds_min[0], batch.bounds_min[1], batch.bounds_min[2]);
                var max = new Vector3(batch.bounds_max[0], batch.bounds_max[1], batch.bounds_max[2]);
                var bounds = new Bounds();
                bounds.SetMinMax(min, max);
                var rp = new RenderParams(material)
                {
                    matProps = block,
                    worldBounds = bounds,
                    shadowCastingMode = ShadowCastingMode.Off,
                };

                if (batch.sim_target == AgesVfxH.AGES_VFX_SIM_GPU && _simulate != null)
                {
                    block.SetBuffer(Particles, _gpu);
                    Dispatch(effect, i, at, slots, mesh, mesh ? emitter.mesh : null);
                    if (mesh) Graphics.RenderMeshIndirect(rp, emitter.mesh, _meshArgs, 1, i);
                    else Graphics.RenderPrimitivesIndirect(rp, MeshTopology.Triangles, _spriteArgs, 1, i);
                }
                else
                {
                    int written = Simulate(world, i, at, slots);
                    if (written == 0) continue;
                    _cpu.SetData(_scratch, at, at, written);
                    block.SetBuffer(Particles, _cpu);
                    if (mesh) Graphics.RenderMeshPrimitives(rp, emitter.mesh, 0, written);
                    else Graphics.RenderPrimitives(rp, MeshTopology.Triangles, 6, written);
                }
            }
        }

        void Dispatch(VfxRegisteredEffect effect, int batch, int first, int slots, bool mesh, Mesh source)
        {
            // The kernel counts live particles into instanceCount.
            if (mesh)
            {
                var args = new GraphicsBuffer.IndirectDrawIndexedArgs[1];
                args[0].indexCountPerInstance = source.GetIndexCount(0);
                args[0].startIndex = source.GetIndexStart(0);
                args[0].baseVertexIndex = source.GetBaseVertex(0);
                _meshArgs.SetData(args, 0, batch, 1);
            }
            else
            {
                var args = new GraphicsBuffer.IndirectDrawArgs[1];
                args[0].vertexCountPerInstance = 6;
                _spriteArgs.SetData(args, 0, batch, 1);
            }
            int kernel = _simulate.FindKernel(mesh ? "AgesVfxSimulateMesh" : "AgesVfxSimulate");
            _simulate.SetBuffer(kernel, "_AgesVfxEmitters", effect.Emitters);
            _simulate.SetBuffer(kernel, "_AgesVfxCurves", effect.Curves);
            _simulate.SetBuffer(kernel, "_AgesVfxGroups", _groups);
            _simulate.SetBuffer(kernel, "_AgesVfxConstants", _constants);
            _simulate.SetBuffer(kernel, "_AgesVfxOut", _gpu);
            _simulate.SetBuffer(kernel, mesh ? "_AgesVfxIndexedArgs" : "_AgesVfxArgs", mesh ? _meshArgs : _spriteArgs);
            _simulate.SetInt("_AgesVfxBatch", batch);
            _simulate.SetInt("_AgesVfxOutFirst", first);
            _simulate.Dispatch(kernel, (slots + 63) / 64, 1, 1);
        }

        public void Dispose()
        {
            _cpu?.Dispose();
            _gpu?.Dispose();
            _groups?.Dispose();
            _constants?.Dispose();
            _spriteArgs?.Dispose();
            _meshArgs?.Dispose();
            if (_scratch.IsCreated) _scratch.Dispose();
            if (_written.IsCreated) _written.Dispose();
            if (_spriteDefault != null) UnityEngine.Object.DestroyImmediate(_spriteDefault);
            if (_meshDefault != null) UnityEngine.Object.DestroyImmediate(_meshDefault);
        }
    }
}

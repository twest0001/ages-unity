// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Vt.Rendering
{
    static class AgesVtIds
    {
        public static readonly int Writes = Shader.PropertyToID("_AgesVtWrites");
        public static readonly int WriteFirst = Shader.PropertyToID("_AgesVtWriteFirst");
        public static readonly int TableSize = Shader.PropertyToID("_AgesVtTableSize");
        public static readonly int Constants = Shader.PropertyToID("_AgesVtConstants");
        public static readonly int TextureIndex = Shader.PropertyToID("_AgesVtTextureIndex");
        public static readonly int PageTable = Shader.PropertyToID("_AgesVtPageTable");
        public static readonly int Atlas0 = Shader.PropertyToID("_AgesVtAtlas0");
        public static readonly int Atlas1 = Shader.PropertyToID("_AgesVtAtlas1");
        public static readonly int Valid = Shader.PropertyToID("_AgesVtValid");
        public static readonly int RenderOrigin = Shader.PropertyToID("_AgesVtRenderOrigin");
        public static readonly int WriteContents = Shader.PropertyToID("_AgesVtWriteContents");
        public static readonly int WriteAxisU = Shader.PropertyToID("_AgesVtWriteAxisU");
        public static readonly int WriteAxisV = Shader.PropertyToID("_AgesVtWriteAxisV");
        public static readonly int WriteAxisUp = Shader.PropertyToID("_AgesVtWriteAxisUp");
        public static readonly int WriteHeight = Shader.PropertyToID("_AgesVtWriteHeight");
        public static readonly int Contents = Shader.PropertyToID("_AgesVtContents");
        public static readonly int FeedbackMipBias = Shader.PropertyToID("_AgesVtFeedbackMipBias");
        public static readonly int ShowLevels = Shader.PropertyToID("_AgesVtShowLevels");
    }

    /// <summary>Draws the pages of the last update, writes the page tables and binds them.</summary>
    sealed class AgesVtPagePass : ScriptableRenderPass
    {
        class PassData
        {
            public AgesVtPagePass pass;
            public Matrix4x4 view, projection;
        }

        readonly Material _tableMaterial;
        readonly MaterialPropertyBlock _block = new MaterialPropertyBlock();
        readonly RenderTargetIdentifier[][] _targets = { new RenderTargetIdentifier[1], new RenderTargetIdentifier[2], new RenderTargetIdentifier[3] };

        public AgesVtPagePass(Shader tableShader)
        {
            _tableMaterial = CoreUtils.CreateEngineMaterial(tableShader);
        }

        public void Dispose() => CoreUtils.Destroy(_tableMaterial);

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var cameraData = frameData.Get<UniversalCameraData>();
            using var builder = renderGraph.AddUnsafePass<PassData>("AGES Virtual Texture pages", out var data);
            data.pass = this;
            data.view = cameraData.GetViewMatrix();
            data.projection = cameraData.GetProjectionMatrix();
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
            {
                var cmd = CommandBufferHelpers.GetNativeCommandBuffer(context.cmd);
                if (!AgesVtWorld.Pending) return;
                AgesVtWorld.Pending = false;
                d.pass.RenderPages(cmd);
                d.pass.WriteTables(cmd);
                d.pass.Bind(cmd);
                cmd.SetViewProjectionMatrices(d.view, d.projection);
            });
        }

        // ---- pages ------------------------------------------------------------

        void RenderPages(CommandBuffer cmd)
        {
            AgesVirtualTextureWriter.SortByOrder();
            int count = (int)AgesVtWorld.Output.page_count, discarded = 0;
            cmd.SetInvertCulling(false);
            for (int i = 0; i < count; i++)
            {
                var page = AgesVtWorld.Pages[i];
                var entry = AgesVtWorld.EntryOfTexture(page.texture.id);
                if (entry == null || entry.pool == null)
                {
                    AgesVtWorld.Discarded[discarded++] = page.id;
                    continue;
                }
                RenderPage(cmd, page, entry);
            }
            cmd.DisableScissorRect();
            AgesVtWorld.Discard(discarded);
        }

        unsafe void RenderPage(CommandBuffer cmd, AgesVtPage page, AgesVtWorld.Entry entry)
        {
            var pool = entry.pool;
            var u = new Vector3(page.axis_u.x, page.axis_u.y, page.axis_u.z);
            var v = new Vector3(page.axis_v.x, page.axis_v.y, page.axis_v.z);
            var up = new Vector3(page.axis_up.x, page.axis_up.y, page.axis_up.z);
            var centre = new Vector3((float)page.center[0], (float)page.center[1], (float)page.center[2]);

            // Looking down -axis_up with u to the right and v upwards.
            var view = new Matrix4x4(
                new Vector4(u.x, v.x, up.x, 0), new Vector4(u.y, v.y, up.y, 0), new Vector4(u.z, v.z, up.z, 0),
                new Vector4(-Vector3.Dot(u, centre), -Vector3.Dot(v, centre), -Vector3.Dot(up, centre), 1));
            var projection = Matrix4x4.Ortho(-page.half_u, page.half_u, -page.half_v, page.half_v, 0f, page.depth);

            var targets = _targets[pool.layers.Length - 1];
            for (int i = 0; i < pool.layers.Length; i++) targets[i] = pool.layers[i];
            cmd.SetRenderTarget(targets, BuiltinRenderTextureType.None);
            var rect = new Rect(page.dest_x * pool.pageTexels, page.dest_y * pool.pageTexels, pool.pageTexels, pool.pageTexels);
            cmd.SetViewport(rect);
            cmd.EnableScissorRect(rect);
            if ((page.flags & AgesVtH.AGES_VT_PAGE_CLEAR) != 0) cmd.ClearRenderTarget(false, true, Color.clear);
            cmd.SetViewProjectionMatrices(view, projection);
            cmd.SetGlobalInteger(AgesVtIds.WriteContents, (int)entry.contents);
            cmd.SetGlobalVector(AgesVtIds.WriteAxisU, u);
            cmd.SetGlobalVector(AgesVtIds.WriteAxisV, v);
            cmd.SetGlobalVector(AgesVtIds.WriteAxisUp, up);
            // The page's centre lies on the top face; heights are measured from the bottom.
            cmd.SetGlobalVector(AgesVtIds.WriteHeight, new Vector4(Vector3.Dot(centre, up) - page.depth, 1f / page.depth));

            var pageBounds = PageBounds(centre, u * page.half_u, v * page.half_v, up * page.depth);
            foreach (var writer in AgesVirtualTextureWriter.All)
            {
                var renderer = writer.Renderer;
                if (renderer == null || !renderer.bounds.Intersects(pageBounds)) continue;
                var materials = renderer.sharedMaterials;
                for (int submesh = 0; submesh < materials.Length; submesh++)
                {
                    var material = materials[submesh];
                    int pass = material != null ? material.FindPass("AgesVtWrite") : -1;
                    if (pass >= 0) cmd.DrawRenderer(renderer, material, submesh, pass);
                }
            }
        }

        static Bounds PageBounds(Vector3 top, Vector3 halfU, Vector3 halfV, Vector3 down)
        {
            var extents = new Vector3(
                Mathf.Abs(halfU.x) + Mathf.Abs(halfV.x) + Mathf.Abs(down.x) * 0.5f,
                Mathf.Abs(halfU.y) + Mathf.Abs(halfV.y) + Mathf.Abs(down.y) * 0.5f,
                Mathf.Abs(halfU.z) + Mathf.Abs(halfV.z) + Mathf.Abs(down.z) * 0.5f);
            return new Bounds(top - 0.5f * down, 2f * extents);
        }

        // ---- page tables --------------------------------------------------------

        void WriteTables(CommandBuffer cmd)
        {
            var output = AgesVtWorld.Output;
            if (output.write_count == 0) return;
            cmd.SetBufferData(AgesVtWorld.WriteBuffer, AgesVtWorld.Writes, 0, 0, (int)output.write_count);
            // Global as well as on the block: Vulkan skips a draw it sees without the buffer.
            cmd.SetGlobalBuffer(AgesVtIds.Writes, AgesVtWorld.WriteBuffer);
            _block.SetBuffer(AgesVtIds.Writes, AgesVtWorld.WriteBuffer);
            for (int i = 0; i < (int)output.range_count; i++)
            {
                var range = AgesVtWorld.Ranges[i];
                var entry = AgesVtWorld.EntryOfTexture(range.texture.id);
                if (entry == null || entry.pageTable == null) continue;
                cmd.SetRenderTarget(entry.pageTable, (int)range.mip);
                _block.SetInteger(AgesVtIds.WriteFirst, (int)range.first);
                // Positions are in mip-0 texels whatever the destination mip.
                _block.SetVector(AgesVtIds.TableSize, new Vector4(entry.pageTable.width, entry.pageTable.height));
                cmd.DrawProcedural(Matrix4x4.identity, _tableMaterial, 0, MeshTopology.Triangles, 6, (int)range.count, _block);
            }
        }

        // ---- globals --------------------------------------------------------------

        void Bind(CommandBuffer cmd)
        {
            var primary = AgesVtWorld.Primary();
            int constants = (int)AgesVtWorld.Output.constant_count;
            if (primary == null || primary.tableId >= constants)
            {
                cmd.SetGlobalInteger(AgesVtIds.Valid, 0);
                return;
            }
            cmd.SetBufferData(AgesVtWorld.ConstantBuffer, AgesVtWorld.Constants, 0, 0, constants);
            cmd.SetGlobalBuffer(AgesVtIds.Constants, AgesVtWorld.ConstantBuffer);
            cmd.SetGlobalInteger(AgesVtIds.TextureIndex, primary.tableId);
            cmd.SetGlobalInteger(AgesVtIds.ShowLevels, AgesVtWorld.ShowMipLevels ? 1 : 0);
            // The constants are relative to the origin of this update.
            cmd.SetGlobalVector(AgesVtIds.RenderOrigin, AgesVtWorld.RenderOrigin);
            cmd.SetGlobalTexture(AgesVtIds.PageTable, primary.pageTable);
            cmd.SetGlobalTexture(AgesVtIds.Atlas0, primary.pool.layers[0]);
            if (primary.pool.layers.Length > 1) cmd.SetGlobalTexture(AgesVtIds.Atlas1, primary.pool.layers[1]);
            cmd.SetGlobalInteger(AgesVtIds.Contents, (int)primary.contents);
            cmd.SetGlobalInteger(AgesVtIds.Valid, 1);
        }
    }
}

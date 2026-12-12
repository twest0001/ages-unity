// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;

namespace Ages.Post.Rendering
{
    /// <summary>
    /// Records the three raster passes of the lens flares: downsample, aperture
    /// blur (one quad per bright pixel) and the ghosts added onto the camera colour.
    /// </summary>
    internal sealed unsafe class AgesPostLensFlarePasses : IDisposable
    {
        static readonly int s_Constants = Shader.PropertyToID("AgesPostConstants");
        static readonly int s_Source = Shader.PropertyToID("_AgesPostFlareSource");

        readonly Material _material;
        readonly MaterialPropertyBlock _properties = new MaterialPropertyBlock();

        class PassData
        {
            public AgesPostLensFlarePasses owner;
            public GraphicsBuffer constants;
            public TextureHandle source;
            public int shaderPass, vertexCount;
        }

        public AgesPostLensFlarePasses(Shader shader)
        {
            _material = CoreUtils.CreateEngineMaterial(shader);
        }

        public void Dispose() => CoreUtils.Destroy(_material);

        public void Record(RenderGraph renderGraph, TextureHandle color, GraphicsBuffer constants,
            int width, int height)
        {
            var desc = renderGraph.GetTextureDesc(color);
            desc.sizeMode = TextureSizeMode.Explicit;
            desc.width = width;
            desc.height = height;
            desc.format = GraphicsFormat.R16G16B16A16_SFloat;
            desc.msaaSamples = MSAASamples.None;
            desc.enableRandomWrite = false;
            desc.filterMode = FilterMode.Bilinear;
            desc.clearBuffer = true;
            desc.clearColor = Color.clear;
            desc.name = "AgesPostFlareInput";
            var input = renderGraph.CreateTexture(desc);
            desc.name = "AgesPostFlareBlur";
            var blur = renderGraph.CreateTexture(desc);

            Add(renderGraph, "AGES Post Flare Downsample", color, input, AccessFlags.Write, constants, 0, 3);
            Add(renderGraph, "AGES Post Flare Blur", input, blur, AccessFlags.Write, constants, 1, 6 * width * height);
            Add(renderGraph, "AGES Post Flare Ghosts", blur, color, AccessFlags.ReadWrite, constants, 2,
                6 * (int)AgesPostH.AGES_POST_LENS_FLARE_COUNT);
        }

        void Add(RenderGraph renderGraph, string name, TextureHandle source, TextureHandle target, AccessFlags access,
            GraphicsBuffer constants, int shaderPass, int vertexCount)
        {
            using (var builder = renderGraph.AddRasterRenderPass<PassData>(name, out var data))
            {
                data.owner = this;
                data.constants = constants;
                data.source = source;
                data.shaderPass = shaderPass;
                data.vertexCount = vertexCount;
                builder.UseTexture(source);
                builder.SetRenderAttachment(target, 0, access);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (PassData d, RasterGraphContext context) =>
                {
                    var properties = d.owner._properties;
                    properties.Clear();
                    properties.SetTexture(s_Source, (Texture)d.source);
                    properties.SetConstantBuffer(s_Constants, d.constants, 0, sizeof(AgesPostGpuConstants));
                    context.cmd.DrawProcedural(Matrix4x4.identity, d.owner._material, d.shaderPass,
                        MeshTopology.Triangles, d.vertexCount, 1, properties);
                });
            }
        }
    }
}

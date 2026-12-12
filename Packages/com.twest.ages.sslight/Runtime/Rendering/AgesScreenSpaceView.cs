// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.ScreenSpace
{
    /// <summary>The library view and GPU resources of one camera.</summary>
    public sealed unsafe class AgesScreenSpaceView
    {
        internal AgesSslightView handle;
        internal uint frameIndex;
        public AgesSslightFrameOutput output;
        internal readonly GraphicsBuffer constants =
            new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesSslightGpuConstants));

        // Surface data of the opaque scene (our own pass) and its depth.
        public RenderTexture depth, normalRoughness, specular, environment, baseColor;
        public RenderTexture hzbClosest, hzbFurthest;
        public RenderTexture aoResult, shadowContact, shadowScreen;
        public RenderTexture ssrTrace, ssrComposite, sceneCopy, previousColor;
        public RenderTexture sssDiffuse, sssData, sssSetup, sssBlur, sssFiltered, sssOutput;
        internal RenderTexture aoRaw, aoSpatial;
        internal readonly RenderTexture[] aoHistory = new RenderTexture[2];
        internal readonly RenderTexture[] ssrHistory = new RenderTexture[2];
        internal RenderTexture[] hzbScratchClosest, hzbScratchFurthest;
        internal Texture2D profiles;

        readonly List<RenderTexture> _textures = new List<RenderTexture>();

        RenderTexture Make(string name, int w, int h, GraphicsFormat format, bool mips = false)
        {
            var d = new RenderTextureDescriptor(Mathf.Max(w, 1), Mathf.Max(h, 1), format, GraphicsFormat.None)
            { enableRandomWrite = true, useMipMap = mips, autoGenerateMips = false };
            var t = new RenderTexture(d) { name = "AGES SS " + name, hideFlags = HideFlags.HideAndDontSave, wrapMode = TextureWrapMode.Clamp };
            t.Create();
            _textures.Add(t);
            return t;
        }

        internal void Allocate(int w, int h, GraphicsFormat color, in AgesSslightResourceSizes s)
        {
            Release();
            var depthDesc = new RenderTextureDescriptor(w, h, RenderTextureFormat.Depth, 32);
            depth = new RenderTexture(depthDesc) { name = "AGES SS depth", hideFlags = HideFlags.HideAndDontSave };
            depth.Create();
            _textures.Add(depth);
            const GraphicsFormat half4 = GraphicsFormat.R16G16B16A16_SFloat, half1 = GraphicsFormat.R16_SFloat;
            normalRoughness = Make("normal", w, h, half4);
            specular = Make("specular", w, h, GraphicsFormat.R8G8B8A8_UNorm);
            environment = Make("environment", w, h, half4);
            baseColor = Make("base colour", w, h, half4);
            sceneCopy = Make("scene", w, h, color);
            if (s.hzb_width > 0)
            {
                int mips = (int)s.hzb_mips;
                hzbClosest = Make("hzb closest", (int)s.hzb_width, (int)s.hzb_height, GraphicsFormat.R32_SFloat, true);
                hzbFurthest = Make("hzb furthest", (int)s.hzb_width, (int)s.hzb_height, GraphicsFormat.R32_SFloat, true);
                hzbScratchClosest = new RenderTexture[mips];
                hzbScratchFurthest = new RenderTexture[mips];
                for (int m = 0; m < mips; m++)
                {
                    int mw = Mathf.Max((int)s.hzb_width >> m, 1), mh = Mathf.Max((int)s.hzb_height >> m, 1);
                    hzbScratchClosest[m] = Make("hzb c" + m, mw, mh, GraphicsFormat.R32_SFloat);
                    hzbScratchFurthest[m] = Make("hzb f" + m, mw, mh, GraphicsFormat.R32_SFloat);
                }
            }
            int aw = (int)s.ao_width, ah = (int)s.ao_height;
            if (aw > 0)
            {
                aoRaw = Make("ao raw", aw, ah, half1);
                aoSpatial = Make("ao spatial", aw, ah, half1);
                aoHistory[0] = Make("ao history 0", aw, ah, half1);
                aoHistory[1] = Make("ao history 1", aw, ah, half1);
                aoResult = Make("ao", w, h, half1);
            }
            shadowContact = Make("contact shadow", w, h, half1);
            shadowScreen = Make("screen shadow", w, h, GraphicsFormat.R8_UNorm);
            int rw = (int)s.ssr_width, rh = (int)s.ssr_height;
            if (rw > 0)
            {
                ssrTrace = Make("ssr", rw, rh, half4);
                ssrHistory[0] = Make("ssr history 0", rw, rh, half4);
                ssrHistory[1] = Make("ssr history 1", rw, rh, half4);
                ssrComposite = Make("ssr composite", w, h, half4);
                previousColor = Make("previous colour", w, h, half4);
            }
            int sw = (int)s.sss_width, sh = (int)s.sss_height;
            if (sw > 0)
            {
                sssDiffuse = Make("sss diffuse", w, h, half4);
                sssData = Make("sss data", w, h, GraphicsFormat.R8G8B8A8_UNorm);
                sssSetup = Make("sss setup", sw, sh, half4);
                sssBlur = Make("sss blur", sw, sh, half4);
                sssFiltered = Make("sss filtered", sw, sh, half4);
                sssOutput = Make("sss out", w, h, half4);
            }
        }

        internal void Release()
        {
            foreach (var t in _textures) { t.Release(); CoreUtils.Destroy(t); }
            _textures.Clear();
        }

        internal void Dispose()
        {
            Release();
            constants.Dispose();
            if (profiles) CoreUtils.Destroy(profiles);
        }
    }
}

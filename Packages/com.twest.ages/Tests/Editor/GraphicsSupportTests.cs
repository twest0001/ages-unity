// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.TestTools;

namespace Ages.Tests
{
    /// <summary>AgesGraphics: the GPU features stay off on OpenGL with one warning that says how to fix it.</summary>
    public class GraphicsSupportTests
    {
        [TearDown] public void TearDown() => AgesGraphics.ResetWarning();

        [Test]
        public void CanRunMatchesTheDevice()
        {
            var api = SystemInfo.graphicsDeviceType;
            bool expected = SystemInfo.supportsComputeShaders && api != GraphicsDeviceType.Null &&
                            api != GraphicsDeviceType.OpenGLCore && api != GraphicsDeviceType.OpenGLES3;
            AgesGraphics.ResetWarning();
            if (!expected && api != GraphicsDeviceType.Null)
                LogAssert.Expect(LogType.Warning, new System.Text.RegularExpressions.Regex("AGES GPU features"));
            Assert.AreEqual(expected, AgesGraphics.CanRun("Test"));
            Assert.AreEqual(expected, AgesGraphics.CanRun("Test")); // the second call logs nothing
        }

        [Test]
        public void MessageNamesTheSystemAndTheFix()
        {
            string m = AgesGraphics.UnsupportedMessage("Sky");
            StringAssert.Contains("Sky", m);
            StringAssert.Contains("Vulkan", m);
        }
    }
}

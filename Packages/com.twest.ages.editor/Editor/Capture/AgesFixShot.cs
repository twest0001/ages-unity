// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// A static method with this attribute builds one before/after inspector screenshot: it returns an
    /// <see cref="AgesFixShot"/>. Run all of them with AgesWindowCapture.CaptureFixShots.
    /// </summary>
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class AgesFixShotAttribute : Attribute { }

    /// <summary>An object with problems, the fixes to press (by button label), and how to remove the object again.</summary>
    public sealed class AgesFixShot
    {
        public string Name;
        public UnityEngine.Object Target;
        public string[] FixLabels = Array.Empty<string>();
        public Action Cleanup;
    }
}

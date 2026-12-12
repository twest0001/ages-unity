// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.EditorKit
{
    /// <summary>
    /// Lists a static, parameterless method (usually a window opener that also has a
    /// [MenuItem]) on the AGES hub under its package.
    /// </summary>
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class AgesToolAttribute : Attribute
    {
        /// <summary>Package that owns the tool, e.g. "com.twest.ages.pcg".</summary>
        public readonly string Package;
        /// <summary>Button text on the hub.</summary>
        public readonly string Name;
        /// <summary>Tooltip.</summary>
        public string Description;
        /// <summary>Lower comes first.</summary>
        public int Order;

        public AgesToolAttribute(string package, string name)
        {
            Package = package;
            Name = name;
        }
    }

    /// <summary>Adds an AgesWindow to the batch screenshot run (AgesWindowCapture.CaptureDocs).</summary>
    [AttributeUsage(AttributeTargets.Class)]
    public sealed class AgesCaptureAttribute : Attribute
    {
        public readonly int Width, Height;
        /// <summary>File name stem under docs/editor-shots/ (default: the type name).</summary>
        public string Name;

        public AgesCaptureAttribute(int width, int height)
        {
            Width = width;
            Height = height;
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;

namespace Ages.Replay
{
    /// <summary>A field the netcode adapters must not record.</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class ReplayIgnoreAttribute : Attribute { }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine.UIElements;

namespace Ages.UiFlow
{
    /// <summary>One live screen. Created by <see cref="UiFlowPlayer"/>.</summary>
    public sealed class UiScreen
    {
        public ulong Id { get; internal set; }
        public UiScreenAsset Asset { get; internal set; }
        public VisualElement Root { get; internal set; }
        public bool IsActive { get; internal set; }

        public event Action<UiScreen> Activated;
        public event Action<UiScreen> Deactivated;
        /// <summary>The screen left its layer; the player destroys it after this.</summary>
        public event Action<UiScreen> Released;
        public event Action<UiScreen> BackRequested;

        internal Focusable LastFocus;
        internal readonly List<ulong> Bindings = new List<ulong>();

        internal void RaiseActivated() => Activated?.Invoke(this);
        internal void RaiseDeactivated() => Deactivated?.Invoke(this);
        internal void RaiseReleased() => Released?.Invoke(this);
        internal void RaiseBackRequested() => BackRequested?.Invoke(this);
    }
}

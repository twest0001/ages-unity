// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.UiFlow
{
    /// <summary>
    /// The canonical key names this binding uses. A key id is the name id of
    /// "kb/&lt;Input System key control name&gt;", "mouse/…" or "pad/…".
    /// </summary>
    public static class UiKeys
    {
        public const string Escape = "kb/escape";
        public const string Enter = "kb/enter";
        public const string MouseLeft = "mouse/left";
        public const string MouseRight = "mouse/right";
        public const string PadSouth = "pad/south";
        public const string PadEast = "pad/east";
        public const string PadWest = "pad/west";
        public const string PadNorth = "pad/north";
        public const string PadStart = "pad/start";
        public const string PadSelect = "pad/select";
        public const string PadLeftShoulder = "pad/leftShoulder";
        public const string PadRightShoulder = "pad/rightShoulder";

        public static uint Id(string name) => string.IsNullOrEmpty(name) ? 0u : AgesCore.NameId(name);
    }
}

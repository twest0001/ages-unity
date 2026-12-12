// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The key catalogue: every key path this binding knows, with its value type and
// flags. A path is "<device>/<Input System control path>".
using System.Collections.Generic;

namespace Ages.InputMapping
{
    public readonly struct InputKey
    {
        public readonly string Path;
        public readonly uint Id;
        public readonly InputValueType ValueType;
        /// <summary>AGES_INPUT_KEY_* bits.</summary>
        public readonly uint Flags;

        internal InputKey(string path, InputValueType valueType, uint flags)
        {
            Path = path;
            Id = AgesCore.NameId(path);
            ValueType = valueType;
            Flags = flags;
        }

        public string Device => Path.Substring(0, Path.IndexOf('/'));
        public string Control => Path.Substring(Path.IndexOf('/') + 1);
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class InputKeys
    {
        public const uint Analog = 1, ButtonAxis = 2, Gamepad = 4, Touch = 8, Gesture = 16, Delta = 32, NotAny = 64;
        /// <summary>The path that matches whichever key is pressed.</summary>
        public const string Any = "any";
        public const uint AnyId = 0xFFFFFFFFu;

        static readonly List<InputKey> s_All = new List<InputKey>();
        static readonly Dictionary<uint, int> s_ById = new Dictionary<uint, int>();

        static InputKeys()
        {
            foreach (var c in new[]
            {
                "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t",
                "u", "v", "w", "x", "y", "z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
                "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12",
                "space", "enter", "tab", "escape", "backspace", "delete", "insert", "home", "end", "pageUp", "pageDown",
                "upArrow", "downArrow", "leftArrow", "rightArrow", "leftShift", "rightShift", "leftCtrl", "rightCtrl",
                "leftAlt", "rightAlt", "leftMeta", "rightMeta", "capsLock", "backquote", "minus", "equals",
                "leftBracket", "rightBracket", "backslash", "semicolon", "quote", "comma", "period", "slash",
                "numpad0", "numpad1", "numpad2", "numpad3", "numpad4", "numpad5", "numpad6", "numpad7", "numpad8",
                "numpad9", "numpadEnter", "numpadPlus", "numpadMinus", "numpadMultiply", "numpadDivide", "numpadPeriod",
            })
                Add("keyboard/" + c, InputValueType.Bool, 0);

            foreach (var c in new[] { "leftButton", "rightButton", "middleButton", "backButton", "forwardButton" })
                Add("mouse/" + c, InputValueType.Bool, 0);
            Add2D("mouse/delta", Delta | Analog | NotAny);
            Add2D("mouse/scroll", Delta | Analog | NotAny);

            Add2D("gamepad/leftStick", Gamepad | Analog | NotAny);
            Add2D("gamepad/rightStick", Gamepad | Analog | NotAny);
            Add("gamepad/leftTrigger", InputValueType.Axis1D, Gamepad | Analog | NotAny);
            Add("gamepad/rightTrigger", InputValueType.Axis1D, Gamepad | Analog | NotAny);
            foreach (var c in new[]
            {
                "buttonSouth", "buttonEast", "buttonWest", "buttonNorth", "leftShoulder", "rightShoulder",
                "leftStickPress", "rightStickPress", "start", "select", "dpad/up", "dpad/down", "dpad/left", "dpad/right",
            })
                Add("gamepad/" + c, InputValueType.Bool, Gamepad);

            Add2D("joystick/stick", Analog | NotAny);
            Add("joystick/trigger", InputValueType.Bool, 0);

            Add("touchscreen/primaryTouch/press", InputValueType.Bool, Touch);
            Add2D("touchscreen/primaryTouch/delta", Touch | Delta | Analog | NotAny);
        }

        static void Add(string path, InputValueType type, uint flags)
        {
            var key = new InputKey(path, type, flags);
            s_ById[key.Id] = s_All.Count;
            s_All.Add(key);
        }

        // A 2-D control and its two axes.
        static void Add2D(string path, uint flags)
        {
            Add(path, InputValueType.Axis2D, flags);
            Add(path + "/x", InputValueType.Axis1D, flags);
            Add(path + "/y", InputValueType.Axis1D, flags);
        }

        public static IReadOnlyList<InputKey> All => s_All;

        /// <summary>The id of a path; 0 for an empty one (unbound).</summary>
        public static uint Id(string path) =>
            string.IsNullOrEmpty(path) ? 0u : path == Any ? AnyId : AgesCore.NameId(path);

        public static bool TryGet(uint id, out InputKey key)
        {
            if (s_ById.TryGetValue(id, out int i))
            {
                key = s_All[i];
                return true;
            }
            key = default;
            return false;
        }

        public static string PathOf(uint id) => id == AnyId ? Any : TryGet(id, out var k) ? k.Path : "";
    }
}

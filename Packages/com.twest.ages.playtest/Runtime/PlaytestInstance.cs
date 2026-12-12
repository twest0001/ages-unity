// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Playtest
{
    public enum PlaytestRole { Solo, Host, Client }

    /// <summary>
    /// Which local copy of the game this is. The editor's launcher starts 2 to 4 copies with
    /// <c>-ages-copy N -ages-copies M</c> (N from 1), copy 1 as host and the others as clients. A game reads this to start a host or join one;
    /// the kit uses it to tile the windows, mute all but the first copy and keep each copy's report files apart.
    /// </summary>
    public static class PlaytestInstance
    {
        static bool s_read;
        static int s_index = 1, s_count = 1, s_port = 7777;
        static PlaytestRole s_role = PlaytestRole.Solo;
        static string s_address = "127.0.0.1";
        static string[] s_args;

        /// <summary>1 for the first copy (the host).</summary>
        public static int Index { get { Read(); return s_index; } }
        public static int Count { get { Read(); return s_count; } }
        public static bool IsMultiCopy => Count > 1;
        public static PlaytestRole Role { get { Read(); return s_role; } }
        public static bool IsHost => Role == PlaytestRole.Host;
        public static int Port { get { Read(); return s_port; } }
        public static string Address { get { Read(); return s_address; } }

        /// <summary>True when the launcher asked the game to start hosting or joining by itself (<c>-ages-autostart</c>).</summary>
        public static bool AutoStart { get { Read(); return Has("-ages-autostart"); } }

        static bool Has(string flag) { foreach (var a in s_args) if (string.Equals(a, flag, StringComparison.OrdinalIgnoreCase)) return true; return false; }

        static string Value(string flag)
        {
            for (int i = 0; i < s_args.Length - 1; i++) if (string.Equals(s_args[i], flag, StringComparison.OrdinalIgnoreCase)) return s_args[i + 1];
            return null;
        }

        static void Read()
        {
            if (s_read) return;
            s_read = true;
            Parse(Environment.GetCommandLineArgs());
        }

        /// <summary>Reads the values from a command line. Public for tests.</summary>
        public static void Parse(string[] args)
        {
            s_args = args ?? new string[0];
            s_index = 1; s_count = 1; s_port = 7777; s_address = "127.0.0.1"; s_role = PlaytestRole.Solo;
            if (int.TryParse(Value("-ages-copy"), out int i)) s_index = Mathf.Clamp(i, 1, 4);
            if (int.TryParse(Value("-ages-copies"), out int c)) s_count = Mathf.Clamp(c, 1, 4);
            if (int.TryParse(Value("-ages-port"), out int p)) s_port = Mathf.Clamp(p, 1024, 65535);
            string addr = Value("-ages-address");
            if (!string.IsNullOrEmpty(addr)) s_address = addr;
            string role = Value("-ages-role");
            if (s_count > 1) s_role = s_index == 1 ? PlaytestRole.Host : PlaytestRole.Client;
            if (role != null && Enum.TryParse(role, true, out PlaytestRole r)) s_role = r;
            s_read = true;
        }

        /// <summary>Tiles the window of this copy on the main display and mutes copies after the first. Called by the kit at start.</summary>
        public static void ApplyWindowLayout()
        {
            if (!IsMultiCopy || Application.isEditor) return;
            var display = Screen.mainWindowDisplayInfo;
            int cols = Count <= 2 ? Count : 2, rows = Count <= 2 ? 1 : 2;
            int w = display.width / cols, h = display.height / rows;
            int col = (Index - 1) % cols, row = (Index - 1) / cols;
            Screen.SetResolution(w, h - 40, FullScreenMode.Windowed);
            Screen.MoveMainWindowTo(display, new Vector2Int(display.workArea.x + col * w, display.workArea.y + row * h));
            if (Index > 1) AudioListener.volume = 0f;
        }
    }
}

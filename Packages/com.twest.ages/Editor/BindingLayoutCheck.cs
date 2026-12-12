// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#pragma warning disable UAC0005 // the loaded-assembly list is wanted exactly as the runtime has it
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;

namespace Ages.EditorTools
{
    /// <summary>
    /// Compiles native/out/gen/layout_dump.c with gcc and compares every sizeof,
    /// offsetof and constant with the generated C# types, and every header hash
    /// with the header on disk.
    /// </summary>
    public static class BindingLayoutCheck
    {
        public struct Result
        {
            public int Headers, Structs, Fields, Constants;
            public List<string> Problems;
        }

        static IEnumerable<Type> BindingClasses() =>
            AppDomain.CurrentDomain.GetAssemblies()
                .Where(a => a.GetName().Name.StartsWith("Ages", StringComparison.Ordinal))
                .SelectMany(a => a.GetTypes())
                .Where(t => t.GetField("HeaderSha256") != null);

        public static string Run(string file, string args, string workingDirectory, out int exitCode)
        {
            var info = new ProcessStartInfo(file, args)
            {
                WorkingDirectory = workingDirectory,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
            };
            using (var p = Process.Start(info))
            {
                var err = p.StandardError.ReadToEndAsync();
                string output = p.StandardOutput.ReadToEnd();
                p.WaitForExit();
                exitCode = p.ExitCode;
                return output + err.Result;
            }
        }

        public static Result Check()
        {
            var result = new Result { Problems = new List<string>() };
            string root = SystemPaths.ProjectRoot;
            var classes = BindingClasses().ToList();

            var sha = SHA256.Create();
            var includes = new HashSet<string> { "native/include" };
            foreach (var cls in classes)
            {
                string header = (string)cls.GetField("HeaderPath").GetValue(null);
                string want = (string)cls.GetField("HeaderSha256").GetValue(null);
                string full = Path.Combine(root, header);
                result.Headers++;
                if (!File.Exists(full)) { result.Problems.Add($"stale: {header} is gone"); continue; }
                string have = BitConverter.ToString(sha.ComputeHash(File.ReadAllBytes(full))).Replace("-", "").ToLowerInvariant();
                if (have != want) result.Problems.Add($"stale: {cls.Name} was generated from another {header} (run scripts/gen_bindings.py)");
                int at = header.IndexOf("/include/", StringComparison.Ordinal);
                if (at > 0) includes.Add(header.Substring(0, at) + "/include");
            }

            Directory.CreateDirectory(Path.Combine(root, "Temp"));
            string exe = Path.Combine(root, "Temp/ages_layout_dump");
            string flags = string.Join(" ", includes.Select(i => $"-I {i}"));
            string log = Run("gcc", $"-std=c11 -Wall -Wextra -Werror {flags} native/out/gen/layout_dump.c -o Temp/ages_layout_dump", root, out int code);
            if (code != 0) { result.Problems.Add("layout dump does not compile: " + log); return result; }
            string dump = Run(exe, "", root, out code);
            if (code != 0) { result.Problems.Add("layout dump failed: " + dump); return result; }

            var types = new Dictionary<string, Type>();
            var constants = new Dictionary<string, FieldInfo>();
            foreach (var cls in classes)
            {
                foreach (var (name, type, size) in (ValueTuple<string, Type, int>[])cls.GetField("Structs").GetValue(null))
                {
                    types[name] = type;
                    if (size != 0 && UnsafeUtility.SizeOf(type) != size)
                        result.Problems.Add($"{name}: AGES_ASSERT_SIZE says {size}, C# {UnsafeUtility.SizeOf(type)}");
                }
                foreach (var f in cls.GetFields().Where(f => f.IsLiteral && f.Name.StartsWith("AGES_", StringComparison.Ordinal)))
                    constants[f.Name] = f;
            }

            var seen = new HashSet<string>();
            foreach (string line in dump.Split('\n'))
            {
                var w = line.Split(' ');
                if (w.Length < 3) continue;
                if (w[0] == "S")
                {
                    result.Structs++;
                    seen.Add(w[1]);
                    if (!types.TryGetValue(w[1], out var t)) { result.Problems.Add($"no C# struct for {w[1]}"); continue; }
                    int size = UnsafeUtility.SizeOf(t);
                    if (size != int.Parse(w[2])) result.Problems.Add($"{w[1]}: sizeof C {w[2]}, C# {size}");
                }
                else if (w[0] == "F")
                {
                    result.Fields++;
                    if (!types.TryGetValue(w[1], out var t)) continue;
                    var field = t.GetField(w[2]) ?? t.GetField(w[2] + "_0");
                    if (field == null) { result.Problems.Add($"{w[1]}.{w[2]}: no C# field"); continue; }
                    int offset = UnsafeUtility.GetFieldOffset(field);
                    if (offset != int.Parse(w[3])) result.Problems.Add($"{w[1]}.{w[2]}: offset C {w[3]}, C# {offset}");
                }
                else if (w[0] == "C")
                {
                    result.Constants++;
                    if (!constants.TryGetValue(w[1], out var f)) { result.Problems.Add($"no C# constant {w[1]}"); continue; }
                    object v = f.GetRawConstantValue();
                    ulong have = v is ulong u ? u : unchecked((ulong)Convert.ToInt64(v));
                    if (have != ulong.Parse(w[2])) result.Problems.Add($"{w[1]}: C {w[2]}, C# {have}");
                }
            }
            foreach (var name in types.Keys.Where(n => !seen.Contains(n)))
                result.Problems.Add($"{name}: not in the layout dump");
            return result;
        }

        [MenuItem("Tools/AGES/Check Binding Layout")]
        static void CheckFromMenu()
        {
            var r = Check();
            if (r.Problems.Count == 0)
                UnityEngine.Debug.Log($"[ages] bindings match: {r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants");
            else UnityEngine.Debug.LogError("[ages] binding problems:\n" + string.Join("\n", r.Problems));
        }
    }
}

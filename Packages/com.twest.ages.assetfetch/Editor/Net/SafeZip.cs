// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Unpacks downloaded archives. Archives are untrusted: entries that would land outside the folder are refused.</summary>
    public static class SafeZip
    {
        /// <summary>Total unpacked size above which an archive is refused (a zip bomb guard).</summary>
        public const long MaxBytes = 4L * 1024 * 1024 * 1024;

        /// <summary>Extracts into <paramref name="folder"/> and returns the relative paths written (forward slashes).</summary>
        static readonly HashSet<string> s_skipped = new HashSet<string> { ".blend", ".max", ".ma", ".mb", ".c4d", ".blend1" };

        public static List<string> Extract(string zipFile, string folder)
        {
            var written = new List<string>();
            string root = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            Directory.CreateDirectory(folder);
            using (var zip = ZipFile.OpenRead(zipFile))
            {
                long total = 0;
                foreach (var e in zip.Entries) total += e.Length;
                if (total > MaxBytes) throw new InvalidDataException("The archive unpacks to more than 4 GiB.");
                foreach (var e in zip.Entries)
                {
                    if (string.IsNullOrEmpty(e.Name)) continue; // a folder entry
                    // Scene files of other programs: Unity would try to launch that program to import them.
                    if (s_skipped.Contains(Path.GetExtension(e.Name).ToLowerInvariant())) continue;
                    string dest = Path.GetFullPath(Path.Combine(folder, e.FullName));
                    if (!dest.StartsWith(root, StringComparison.Ordinal))
                        throw new InvalidDataException("The archive has an entry outside its folder: " + e.FullName);
                    Directory.CreateDirectory(Path.GetDirectoryName(dest));
                    e.ExtractToFile(dest, true);
                    written.Add(dest.Substring(root.Length).Replace('\\', '/'));
                }
            }
            return written;
        }
    }
}

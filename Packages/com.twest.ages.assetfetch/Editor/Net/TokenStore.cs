// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>
    /// Account tokens, kept in this user's editor preferences on this computer only: never in the project, never in a
    /// file that is committed, and never written to a log. Callers pass the token only to the request that needs it.
    /// </summary>
    public static class TokenStore
    {
        const string RealPrefix = "AGES.AssetFetch.Token.";
        /// <summary>Tests set this so they never touch the owner's real token.</summary>
        public static string PrefixOverride;
        static string Prefix => PrefixOverride ?? RealPrefix;

        public static string Get(string source) => EditorPrefs.GetString(Prefix + source, "");
        public static bool Has(string source) => Get(source).Length > 0;
        public static void Set(string source, string token) => EditorPrefs.SetString(Prefix + source, (token ?? "").Trim());
        public static void Forget(string source) => EditorPrefs.DeleteKey(Prefix + source);

        /// <summary>"Token" for a personal API token (Sketchfab account settings) or "Bearer" for an OAuth access token.</summary>
        public static string Scheme(string source) => EditorPrefs.GetString(Prefix + source + ".scheme", "Token");
        public static void SetScheme(string source, string scheme) => EditorPrefs.SetString(Prefix + source + ".scheme", scheme == "Bearer" ? "Bearer" : "Token");

        /// <summary>Tests use this to avoid touching real preferences.</summary>
        public static void Clear(string source)
        {
            Forget(source);
            EditorPrefs.DeleteKey(Prefix + source + ".scheme");
        }
    }
}

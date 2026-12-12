// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Security.Cryptography;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEngine;

namespace Ages.EditorTools
{
    /// <summary>
    /// Acceptance of the Unreal Engine EULA, recorded per project and per user in
    /// UserSettings/. A changed EULA file asks again.
    /// </summary>
    public static class AgesLicense
    {
        /// <summary>Draft wording; the owner approves it before any distribution.</summary>
        public const string ForkNotice =
            "Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties.";

        public const string EulaPath = "Packages/com.twest.ages/LICENSE-UnrealEngine-EULA.md";
        const string AcceptancePath = "UserSettings/AgesLicenseAcceptance.json";

        [Serializable]
        class Record { public bool accepted; public string eulaSha256; public string utc; }

        static string EulaHash()
        {
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(File.ReadAllBytes(Path.GetFullPath(EulaPath)))).Replace("-", "");
        }

        public static bool Accepted
        {
            get
            {
                if (!File.Exists(AcceptancePath)) return false;
                var r = JsonUtility.FromJson<Record>(File.ReadAllText(AcceptancePath));
                return r != null && r.accepted && r.eulaSha256 == EulaHash();
            }
        }

        public static void Accept()
        {
            Directory.CreateDirectory("UserSettings");
            File.WriteAllText(AcceptancePath, JsonUtility.ToJson(
                new Record { accepted = true, eulaSha256 = EulaHash(), utc = DateTime.UtcNow.ToString("o") }, true));
        }

        public static void Revoke()
        {
            if (File.Exists(AcceptancePath)) File.Delete(AcceptancePath);
        }
    }

    /// <summary>Refuses player builds until the EULA is accepted (or only warns).</summary>
    public sealed class AgesLicenseGate : IPreprocessBuildWithReport
    {
        const string SettingsPath = "ProjectSettings/AgesSettings.json";

        [Serializable]
        class Settings { public bool blockBuildsUntilAccepted = true; }

        /// <summary>Project setting, default on. Off: a build only logs a notice.</summary>
        public static bool blockBuildsUntilAccepted
        {
            get => !File.Exists(SettingsPath) || JsonUtility.FromJson<Settings>(File.ReadAllText(SettingsPath)).blockBuildsUntilAccepted;
            set => File.WriteAllText(SettingsPath, JsonUtility.ToJson(new Settings { blockBuildsUntilAccepted = value }, true));
        }

        public const string Refusal =
            "AGES: player builds are blocked until the Unreal Engine EULA is accepted. Open Tools/AGES/About.";

        public int callbackOrder => 0;

        public void OnPreprocessBuild(BuildReport report)
        {
            if (AgesLicense.Accepted) return;
            if (blockBuildsUntilAccepted) throw new BuildFailedException(Refusal);
            Debug.LogWarning("AGES: " + AgesLicense.ForkNotice + " This build was made without recorded acceptance (Tools/AGES/About).");
        }
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;

namespace Ages.Credits.EditorTools
{
    /// <summary>Why a problem was raised; the window maps each code to its fix.</summary>
    public enum LicenceProblemCode
    {
        UnknownLicence, NonCommercial, NoDerivatives, ShareAlike, CustomLicence,
        MissingAuthor, CreditsOutOfDate, NoLicenceText, FilesMissing, Unrecorded,
    }

    public sealed class LicenceProblem
    {
        public AgesSeverity Severity;
        public LicenceProblemCode Code;
        public string Message;
        /// <summary>Record the problem is on; null for an unrecorded folder.</summary>
        public string RecordId;
        /// <summary>Folder for <see cref="LicenceProblemCode.Unrecorded"/>.</summary>
        public string Path;
        public string FixLabel;
    }

    /// <summary>The checks behind the licence window, the build gate and the batch validator. No editor state: easy to test.</summary>
    public static class LicenceChecker
    {
        /// <summary>
        /// Checks every record. <paramref name="pathExists"/> says whether a project path is still there;
        /// <paramref name="listFolders"/> lists the sub-folders of a project folder; <paramref name="creditsText"/> is the current CREDITS.md.
        /// </summary>
        public static List<LicenceProblem> Check(LicenceFile file, Func<string, bool> pathExists, Func<string, IEnumerable<string>> listFolders,
            string creditsText)
        {
            var list = new List<LicenceProblem>();
            bool commercial = file.settings.commercialGame;
            string expected = CreditsGenerator.Markdown(file);
            bool creditsStale = file.records.Count > 0 && (creditsText ?? "") != expected;

            foreach (var r in file.records)
            {
                var lic = r.Licence;
                string label = string.IsNullOrEmpty(r.name) ? r.id : r.name;
                if (lic.Id == LicenceCatalog.Unknown)
                    list.Add(Make(AgesSeverity.Error, LicenceProblemCode.UnknownLicence, r,
                        $"{label}: the license is unknown, so nobody can tell if it may ship. Open the source page and set the license."));
                else if (lic.Id == LicenceCatalog.Custom)
                    list.Add(Make(AgesSeverity.Warning, LicenceProblemCode.CustomLicence, r,
                        $"{label}: a custom license. Paste its text into the record and check it allows your game."));
                if (lic.NonCommercial)
                    list.Add(Make(commercial ? AgesSeverity.Error : AgesSeverity.Warning, LicenceProblemCode.NonCommercial, r,
                        commercial
                            ? $"{label}: {lic.Name} is non-commercial and cannot ship in a paid game. Replace the asset (or untick 'Commercial game' if the game is free)."
                            : $"{label}: {lic.Name} is non-commercial. Fine in a free game; replace it before you sell."));
                if (lic.NoDerivatives && r.inGame)
                    list.Add(Make(AgesSeverity.Warning, LicenceProblemCode.NoDerivatives, r,
                        $"{label}: {lic.Name} forbids shipping a changed copy, and setup converts, rescales and re-materials the asset. Ask the author or replace it."));
                if (lic.ShareAlike && r.inGame)
                    list.Add(Make(AgesSeverity.Warning, LicenceProblemCode.ShareAlike, r,
                        $"{label}: {lic.Name} asks that changes are shared under the same license. Check what that means for your game."));
                if (lic.RequiresCredit && r.inGame && string.IsNullOrWhiteSpace(r.author) && string.IsNullOrWhiteSpace(r.creditText))
                    list.Add(Make(AgesSeverity.Error, LicenceProblemCode.MissingAuthor, r,
                        $"{label}: {lic.Name} needs the author's name in the credits, and none is recorded."));
                if (lic.Id != LicenceCatalog.Unknown && lic.Id != LicenceCatalog.Own && string.IsNullOrWhiteSpace(r.licenceText) && string.IsNullOrWhiteSpace(r.proofPath))
                    list.Add(Make(AgesSeverity.Warning, LicenceProblemCode.NoLicenceText, r,
                        $"{label}: no license text or screenshot is saved with the record.", "Save license text"));
                if (r.paths.Count > 0 && r.paths.All(p => !pathExists(p)))
                    list.Add(Make(AgesSeverity.Info, LicenceProblemCode.FilesMissing, r,
                        $"{label}: none of its files are in the project any more.", "Remove record"));
            }

            if (creditsStale && file.records.Any(r => r.inGame && r.Licence.RequiresCredit))
                list.Add(new LicenceProblem
                {
                    Severity = AgesSeverity.Warning, Code = LicenceProblemCode.CreditsOutOfDate,
                    Message = "CREDITS.md does not match the records, and some assets need a credit.", FixLabel = "Update credits",
                });

            foreach (string root in file.settings.scanFolders)
            {
                if (string.IsNullOrWhiteSpace(root)) continue;
                foreach (string folder in listFolders(root.TrimEnd('/')))
                    if (!file.records.Any(r => r.Covers(folder) || r.paths.Any(p => p.StartsWith(folder + "/", StringComparison.Ordinal))))
                        list.Add(new LicenceProblem
                        {
                            Severity = AgesSeverity.Warning, Code = LicenceProblemCode.Unrecorded, Path = folder,
                            Message = $"{folder} has no license record.", FixLabel = "Add record",
                        });
            }

            return list.OrderByDescending(p => p.Severity).ThenBy(p => p.Message, StringComparer.Ordinal).ToList();
        }

        static LicenceProblem Make(AgesSeverity sev, LicenceProblemCode code, LicenceRecord r, string message, string fix = null) =>
            new LicenceProblem { Severity = sev, Code = code, RecordId = r.id, Message = message, FixLabel = fix };

        /// <summary>Check against the real project.</summary>
        public static List<LicenceProblem> CheckProject()
        {
            var file = LicenceStore.Load();
            string root = LicenceStore.ProjectRoot;
            return Check(file,
                p => File.Exists(Path.Combine(root, p)) || Directory.Exists(Path.Combine(root, p)),
                folder =>
                {
                    string full = Path.Combine(root, folder);
                    return Directory.Exists(full)
                        ? Directory.GetDirectories(full).Select(d => folder + "/" + Path.GetFileName(d)).OrderBy(x => x, StringComparer.Ordinal)
                        : Enumerable.Empty<string>();
                },
                CreditsGenerator.ReadCurrent(LicenceStore.Folder));
        }

        /// <summary>One line per problem, for logs and the batch validator.</summary>
        public static string Describe(LicenceProblem p) => $"{p.Severity}: {p.Message}";
    }
}

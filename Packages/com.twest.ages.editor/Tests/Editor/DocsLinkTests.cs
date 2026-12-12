// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEngine;

namespace Ages.EditorKit.Tests
{
    /// <summary>Every Docs button and help link opens a real page, installed or not.</summary>
    public sealed class DocsLinkTests
    {
        static string Repo => Path.GetDirectoryName(Application.dataPath);

        [Test]
        public void EveryHubSystemDocsLinkResolvesToARealPage()
        {
            foreach (var e in AgesCatalog.LoadShipped().Entries)
            {
                var r = AgesDocs.Resolve($"Packages/{e.name}/Documentation~/index.md");
                if (r.IsLocal) Assert.IsTrue(File.Exists(r.Path), $"{e.name}: {r.Path}");
                else StringAssert.StartsWith(AgesDocs.Repository, r.Url, e.name);
                Assert.IsNotEmpty(r.Target, e.name);
            }
        }

        [Test]
        public void MissingIndexFallsBackToReadme()
        {
            var r = AgesDocs.Resolve("Packages/com.twest.virtualgeometry/Documentation~/index.md");
            Assert.IsTrue(r.IsLocal, "the package is in this project");
            StringAssert.EndsWith("README.md", r.Path);
        }

        [Test]
        public void PackageThatIsNotInstalledOpensTheRepositoryPage()
        {
            var r = AgesDocs.Resolve("Packages/com.twest.ages.cloth/Documentation~/index.md", _ => null, _ => false, "/none", AgesCatalogUrl);
            Assert.IsFalse(r.IsLocal);
            StringAssert.StartsWith(AgesDocs.Repository, r.Url);
            StringAssert.Contains("com.twest.ages.cloth", r.Url);
            var unknown = AgesDocs.Resolve("Packages/com.twest.unlisted/README.md", _ => null, _ => false, "/none", _ => null);
            Assert.AreEqual(AgesDocs.Repository + "/tree/main/Packages/com.twest.unlisted", unknown.Url);
        }

        [Test]
        public void RepositoryDocsPathOutsideTheRepositoryOpensTheWeb()
        {
            var r = AgesDocs.Resolve("docs/systems/nav/EDITOR.md#top", _ => null, _ => false, "/user/project", _ => null);
            Assert.AreEqual(AgesDocs.Repository + "/blob/main/docs/systems/nav/EDITOR.md#top", r.Url);
        }

        [Test]
        public void EveryPageNamedInSourceExists()
        {
            // Literal "Packages/com.twest.../x.md" and "docs/systems/..." strings in the sources.
            var rx = new Regex("\"((?:Packages/com\\.twest[^\"#{}$]*|docs/systems/[^\"#{}$]*))(?:#[^\"]*)?\"");
            var missing = Directory.GetFiles(Path.Combine(Repo, "Packages"), "*.cs", SearchOption.AllDirectories)
                .Where(f => !f.Contains("/Tests/") && !f.Contains("/Library/"))
                .SelectMany(f => rx.Matches(File.ReadAllText(f)).Cast<Match>().Select(m => (f, m.Groups[1].Value)))
                .Where(t => t.Item2.EndsWith(".md") && (Directory.Exists(Path.Combine(Repo, "docs")) || !t.Item2.StartsWith("docs/")) && !File.Exists(Path.Combine(Repo, t.Item2)))
                .Select(t => t.Item2).Distinct().ToList();
            Assert.IsEmpty(missing, "pages named in source that do not exist: " + string.Join(", ", missing));
        }

        static string AgesCatalogUrl(string package) => AgesCatalog.LoadShipped().Find(package)?.docsUrl;
    }
}

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorTools;
using NUnit.Framework;

namespace Ages.EditorKit.Tests
{
    /// <summary>The Hub's "Native library import settings" step: the check and the fixer share one rule, and shipped metas already satisfy it.</summary>
    public sealed class NativePluginSettingsTests
    {
        [Test]
        public void OnlyTheLoaderAndTheAudioShimLoadInTheEditor()
        {
            Assert.IsTrue(NativePluginSettings.IsEditorLibrary("Packages/com.twest.ages/Plugins/Linux/x86_64/libages_loader.so"));
            Assert.IsTrue(NativePluginSettings.IsEditorLibrary("Packages/com.twest.ages/Plugins/Windows/x86_64/ages_loader.dll"));
            Assert.IsTrue(NativePluginSettings.IsEditorLibrary("Packages/com.twest.ages.audiograph/Plugins/Linux/x86_64/libAudioPluginAgesGraph.so"));
            Assert.IsFalse(NativePluginSettings.IsEditorLibrary("Packages/com.twest.ages.post/Plugins/Linux/x86_64/libages_post.so"));
        }

        [Test]
        public void ShippedLibrariesNeedNoChange()
        {
            Assert.AreEqual(0, NativePluginSettings.Pending(), "a packaged library .meta does not match the platform: run python3 -I scripts/check_plugin_metas.py");
        }

        [Test]
        public void ConfigureChangesNothingWhenNothingIsPending()
        {
            Assert.AreEqual(0, NativePluginSettings.Configure());
            Assert.AreEqual(0, NativePluginSettings.Pending());
        }
    }
}

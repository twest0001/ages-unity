// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using NUnit.Framework;
using UnityEngine.TestTools;

namespace Ages.Tests
{
    /// <summary>
    /// The loader can be reset under a live editor (a plugin reimport) while SessionState still says it was
    /// initialised. EnsureInitialized must re-initialise it before ages_loader_set_parallel runs.
    /// </summary>
    public unsafe class HostInitTests
    {
        Func<bool> _probe;

        [SetUp] public void SetUp() { _probe = AgesHost.LoaderReadyProbe; }
        [TearDown] public void TearDown() { AgesHost.LoaderReadyProbe = _probe; AgesHost.EnsureInitialized(); }

        // Answers like set_parallel would (STATE on a loader that is not ready) without clearing the callbacks.
        static int SetParallelResult() => AgesLoaderNative.ages_loader_find(null, null) == AgesAbiH.AGES_ERR_STATE ? AgesAbiH.AGES_ERR_STATE : 0;

        [Test]
        public void EnsureInitializedMakesSetParallelSucceed()
        {
            AgesHost.EnsureInitialized();
            Assert.IsTrue(AgesHost.IsReady);
            Assert.GreaterOrEqual(SetParallelResult(), 0, "set_parallel after EnsureInitialized");
        }

        [Test]
        public void RegisterOrderIsInitThenSetParallel()
        {
            // The probe is what HostParallel.Register depends on: a ready loader accepts set_parallel.
            AgesHost.EnsureInitialized();
            Assert.IsTrue(AgesHost.LoaderReadyProbe());
            HostParallel.Register();
            Assert.GreaterOrEqual(SetParallelResult(), 0);
        }

        [Test]
        public void ReinitialisesWhenLoaderReportsNotReady()
        {
            AgesHost.EnsureInitialized();
            // A reset loader answers "not ready" once, as a freshly loaded library does; the host must
            // then run its init path (which accepts a loader that is in fact ready) and register again.
            int calls = 0;
            var real = _probe;
            AgesHost.LoaderReadyProbe = () => calls++ < 2 ? false : real();
            int before = AgesHost.InitCount;
            AgesHost.EnsureInitialized();
            Assert.Greater(AgesHost.InitCount, before, "ages_loader_init ran again");
            Assert.IsTrue(AgesHost.IsReady);
            Assert.GreaterOrEqual(SetParallelResult(), 0);
        }

        [Test]
        public void FailedInitLogsOneErrorAndThrowsTheReasonWithoutRetryStorm()
        {
            AgesHost.EnsureInitialized();
            AgesHost.LoaderReadyProbe = () => throw new DllNotFoundException("ages_loader gone");
            LogAssert.Expect(UnityEngine.LogType.Error, new System.Text.RegularExpressions.Regex(@"\[ages\] the AGES loader is not initialized \(.*ages_loader gone"));
            var e1 = Assert.Throws<AgesException>(AgesHost.EnsureInitialized);
            StringAssert.Contains("ages_loader gone", e1.Message);
            // Repeated calls within the retry window throw the same message and log nothing more.
            for (int i = 0; i < 50; i++)
                Assert.Throws<AgesException>(AgesHost.EnsureInitialized);
            LogAssert.NoUnexpectedReceived();
            AgesHost.LoaderReadyProbe = _probe;
            AgesHost.ResetFailureForTests();
        }
    }
}

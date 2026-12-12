// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;

namespace Ages.EditorKit
{
    /// <summary>
    /// One thing a system needs before it works: a renderer feature, a project setting, a scene object, a default
    /// asset. <see cref="IsDone"/> looks at the project (so running a step twice changes nothing) and
    /// <see cref="Apply"/> does it.
    /// </summary>
    public sealed class AgesSetupStep
    {
        public string Name;
        public string Detail;
        /// <summary>True when the step is about the open scene (so it is open again in every new scene).</summary>
        public bool SceneScope;
        public Func<bool> IsDone;
        public Action Apply;
        /// <summary>Undoes what Undo cannot (project settings). Optional; scene and asset changes are undone for every step.</summary>
        public Action Revert;
    }

    /// <summary>
    /// A system's setup, found by the Hub in every editor assembly (a class with a public parameterless constructor).
    /// Several providers for one package are allowed; their steps are added together.
    /// </summary>
    public interface IAgesSystemSetup
    {
        /// <summary>The package name, for example com.twest.ages.sky.</summary>
        string Package { get; }

        /// <summary>Every step the system needs, done or not.</summary>
        IEnumerable<AgesSetupStep> Steps();
    }
}

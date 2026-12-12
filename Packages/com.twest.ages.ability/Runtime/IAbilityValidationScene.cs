// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.Ability
{
    /// <summary>
    /// A scene the batch validator can drive without Play mode: implement it on a
    /// component and keep everything that happens a function of Begin and the ticks.
    /// </summary>
    public interface IAbilityValidationScene
    {
        /// <summary>Key of this scene's expected checksums in Validation/golden.json.</summary>
        string ValidationId { get; }
        /// <summary>Creates the world and the actors; returns the world.</summary>
        AbilityWorld Begin();
        /// <summary>One fixed frame: whatever the scene's script does, then the world step.</summary>
        void Tick(float dt);
        /// <summary>A hash of every attribute that matters.</summary>
        ulong Checksum();
        /// <summary>Adds data-only actors that carry running effects.</summary>
        void BeginCrowd(int count);
        void End();
    }
}

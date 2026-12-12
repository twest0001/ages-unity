// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/
//           Public/GameplayPrediction.h, Private/GameplayPrediction.cpp (FPredictionKey fields and
//           generation, FReplicatedPredictionKeyMap ring)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
using System;
using System.Runtime.InteropServices;

namespace Ages.Netcode
{
    /// <summary>
    /// Names one client-side attempt; layout of ages_ab_pkey. Keys wrap within [1, 32767], so they
    /// are only compared for equality.
    /// </summary>
    [Serializable]
    [StructLayout(LayoutKind.Sequential, Size = 8)]
    public struct PredictionKey : IEquatable<PredictionKey>
    {
        public const ushort ServerInitiated = 1;
        public short Current;
        /// <summary>The key this one depends on, 0 for none.</summary>
        [UnityEngine.Tooltip("The key this one depends on, 0 for none.")]
        public short Base;
        public ushort Flags;
        ushort _pad;

        public bool IsValid => Current > 0;
        public bool IsServerInitiated => (Flags & ServerInitiated) != 0;
        public bool Equals(PredictionKey o) => Current == o.Current && IsServerInitiated == o.IsServerInitiated;
        public override bool Equals(object o) => o is PredictionKey k && Equals(k);
        public override int GetHashCode() => (Current << 1) | (Flags & 1);

        public static PredictionKey Next(ref short generator)
        {
            short current = generator > 0 ? generator : (short)1;
            generator = current == short.MaxValue ? (short)1 : (short)(current + 1);
            return new PredictionKey { Current = current };
        }
    }

    /// <summary>The server's accepted keys for one object, indexed by key % 32.</summary>
    public sealed class PredictionAckRing
    {
        public const int Slots = 32;
        public readonly PredictionKey[] Keys = new PredictionKey[Slots];

        public void Put(PredictionKey key)
        {
            if (key.IsValid && !key.IsServerInitiated) Keys[key.Current % Slots] = key;
        }

        public bool Has(short key) => key > 0 && Keys[key % Slots].Current == key;
    }
}

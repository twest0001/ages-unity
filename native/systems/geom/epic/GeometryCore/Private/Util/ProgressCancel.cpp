// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Private/Util/ProgressCancel.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Util/ProgressCancel.h"

using namespace ages::geom;

void FProgressCancel::StartWorkScope(FProgressData& SaveProgressFrameOut, float StepSize, const FText& Message)
{
	SaveProgressFrameOut = Progress;
	Progress.ScopeDepth++;
	float SavedMax = Progress.CurrentMax;
	float SavedRange = Progress.Range();
	// Note: New min/max are clamped to the saved max to prevent going outside the active scope
	// The clamp on CurrentMin should do nothing as the ProgressFraction should already be prevented from exceeding the range max
	Progress.CurrentMin = FMathf::Min(ProgressFraction, SavedMax);
	Progress.CurrentMax = FMathf::Min(ProgressFraction + SavedRange * StepSize, SavedMax);
	if (!Message.IsEmpty()) // if message is empty, let any parent-scope message persist to this scope
	{
		SetProgressMessage(Message);
	}
}

void FProgressCancel::EndWorkScope(const FProgressData& SavedProgressFrame)
{
	if (!ensureMsgf(Progress.ScopeDepth == SavedProgressFrame.ScopeDepth + 1,
		TEXT("ScopeDepth (%d) not 1 less than saved ScopeDepth (%d): Likely incorrect use of FProgressScope"),
		Progress.ScopeDepth, SavedProgressFrame.ScopeDepth))
	{
		if (SavedProgressFrame.ScopeDepth + 1 > Progress.ScopeDepth || Progress.CurrentMax > SavedProgressFrame.CurrentMax)
		{
			return; // ignore invalid scope rather than potentially allow the active range to go backward
		}
	}

	ProgressFraction = Progress.CurrentMax;
	PublishProgress(); // AGES
	{
		bool bWasEmpty = Progress.Message.IsEmpty();
		Progress = SavedProgressFrame;
		if (!bWasEmpty || !Progress.Message.IsEmpty())
		{
			FScopeLock MessageLock(&MessageCS);
			ProgressMessage = Progress.Message;
		}
	}
}

FProgressCancel::FProgressScope::FProgressScope(FProgressCancel* ProgressCancel, float ProgressAmount, const FText& Message) : ProgressCancel(ProgressCancel)
{
	if (ProgressCancel)
	{
		ProgressCancel->StartWorkScope(SavedProgressData, ProgressAmount, Message);
	}
}

FProgressCancel::FProgressScope FProgressCancel::CreateScopeTo(FProgressCancel* ProgressCancel, float ProgressTo, const FText& Message)
{
	if (ProgressCancel)
	{
		float Range = ProgressCancel->Progress.Range();
		float ProgressBy = 0;
		if (Range > 0)
		{
			float TargetProgress = FMathf::Max(ProgressCancel->ProgressFraction, ProgressCancel->Progress.CurrentMin + Range * ProgressTo);
			ProgressBy = (TargetProgress - ProgressCancel->ProgressFraction) / Range;
		}
		return FProgressScope(ProgressCancel, ProgressBy, Message);
	}
	return FProgressScope();
}



void FProgressCancel::FProgressScope::Done()
{
	if (ensure(!bEnded) && ProgressCancel)
	{
		ProgressCancel->EndWorkScope(SavedProgressData);
	}
	bEnded = true;
}

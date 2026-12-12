// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/ComputeFramework/Shaders/Private/ComputeDataInterfaceBuffer.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if {DI}_WRITABLE
RWStructuredBuffer<{T}> {DI}_Values;
#else
StructuredBuffer<{T}> {DI}_Values;
#endif

uint {DI}_ReadNumValues() { return {DI}_NumValues; }
{T} {DI}_ReadValue(uint Index) { return {DI}_Values[Index]; }
{T} {DI}_ReadValueUAV(uint Index) { return {DI}_Values[Index]; }

#if {DI}_WRITABLE
void {DI}_WriteValue(uint Index, {T} Value)
{
    if (Index < {DI}_NumValues) {DI}_Values[Index] = Value;
}
#if {DI}_ATOMIC
void {DI}_WriteAtomicAdd(uint Index, {T} Value)
{
    if (Index < {DI}_NumValues) InterlockedAdd({DI}_Values[Index], Value);
}
void {DI}_WriteAtomicMin(uint Index, {T} Value)
{
    if (Index < {DI}_NumValues) InterlockedMin({DI}_Values[Index], Value);
}
void {DI}_WriteAtomicMax(uint Index, {T} Value)
{
    if (Index < {DI}_NumValues) InterlockedMax({DI}_Values[Index], Value);
}
#endif
#endif

// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
StructuredBuffer<float> {DI}_Mask;

uint {DI}_ReadNumVertices() { return {DI}_NumVertices; }
float {DI}_ReadMask(uint VertexIndex) { return {DI}_Mask[VertexIndex]; }

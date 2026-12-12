// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Places a vertex of a collection mesh by its piece. TEXCOORD3.x is the node
// index; _AgesPieces holds one ages_transform per node, in world space. Drawn
// instanced (destructibles sharing a collection), instance i reads the nodes at
// i * _AgesNodeCount.
#ifndef AGES_DESTRUCT_PIECE_INCLUDED
#define AGES_DESTRUCT_PIECE_INCLUDED

struct AgesPiece
{
    float4 rot;
    float3 pos;
    float pad0;
    float3 scale;
    float pad1;
};

StructuredBuffer<AgesPiece> _AgesPieces;
float _AgesNodeCount;

float3 AgesQuatRotate(float4 q, float3 v)
{
    float3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void AgesPlaceVertexInstance(float2 node, uint instance, float3 positionOS, float3 normalOS, out float3 positionWS, out float3 normalWS)
{
    AgesPiece piece = _AgesPieces[instance * (uint)(_AgesNodeCount + 0.5) + (uint)(node.x + 0.5)];
    positionWS = piece.pos + AgesQuatRotate(piece.rot, positionOS * piece.scale);
    // Inverse-transpose of a per-axis scale (a removed piece has scale 0 and no area).
    normalWS = AgesQuatRotate(piece.rot, normalize(normalOS / max(piece.scale, 1e-6)));
}

void AgesPlaceVertex(float2 node, float3 positionOS, float3 normalOS, out float3 positionWS, out float3 normalWS)
{
    AgesPlaceVertexInstance(node, 0u, positionOS, normalOS, positionWS, normalWS);
}

// Shader Graph custom function: world-space position and normal.
void AgesDestructPiece_float(float Node, float3 Position, float3 Normal, out float3 PositionWS, out float3 NormalWS)
{
    AgesPlaceVertex(float2(Node, 0), Position, Normal, PositionWS, NormalWS);
}

// The same for instanced drawing: Instance is the Instance ID node.
void AgesDestructPieceInstanced_float(float Node, float Instance, float3 Position, float3 Normal, out float3 PositionWS, out float3 NormalWS)
{
    AgesPlaceVertexInstance(float2(Node, 0), (uint)(Instance + 0.5), Position, Normal, PositionWS, NormalWS);
}

#endif

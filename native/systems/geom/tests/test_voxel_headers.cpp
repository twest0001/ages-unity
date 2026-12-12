// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compile check for the ported distance-field headers no operation includes: every member
// of each template has to build.

#include <stdio.h>

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Implicit/CachingMeshSDF.h"
#include "Implicit/SweepingMeshSDF.h"
#include "Spatial/FastWinding.h"
#include "Spatial/MeshWindingNumberGrid.h"

template class ages::geom::TCachingMeshSDF<ages::geom::FDynamicMesh3>;
template class ages::geom::TSweepingMeshSDF<ages::geom::FDynamicMesh3>;
template class ages::geom::TMeshWindingNumberGrid<ages::geom::FDynamicMesh3>;

int main()
{
    printf("AGES-PASS geom voxel headers: compiled\n");
    return 0;
}

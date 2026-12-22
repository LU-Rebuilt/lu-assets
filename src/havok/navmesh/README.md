# Havok AI navmesh (.hkt)

**Extension:** `.hkt`
**Used by:** early LEGO Universe clients; found beside a zone's `.luz` in the 0.179.12 to 0.189.15 clients and in internal builds, not in later ones

## Overview

A `.hkt` file is a Havok tagfile (see [tagged/](../tagged/)) holding a zone's walkable
ground as Havok AI built it, and a coarse graph for searching long paths. The 80 distinct
files in the client history all have the same two objects.

`hkai_navmesh_parse` reads every member of both. A member it does not know is named in
`HkaiNavMeshFile::unmodeled`; no known file has one. `navmesh-tools` shows these files and
converts them to DarkflameServer navmeshes.

## hkaiNavMesh

| Member | What it holds in the 80 files |
|--------|-------------------------------|
| `vertices` | world positions, Y up. `w` is not a coordinate: leftover values in half of them |
| `faces` | 688,296 polygons of 3 to 48 sides |
| `edges` | 2,516,753, stored face by face in order around each face |
| `userEdges` | hand-placed links; none. Only in class version 3 |
| `numRegions` | number of connected areas |
| `aabb` | bounds |
| `sectionDependencies`, `sectionUid`, `runtimeId` | none, 0, 0 |

| Face member | |
|--------|--|
| `startEdgeIndex`, `numEdges` | its edges |
| `regionId` | its connected area |
| `clusterIndex` | its node in the path graph |
| `data` | 1 or 10 |
| `flags`, `numUserEdges`, `startUserEdgeIndex` | always 0, 0, -1 |

| Edge member | |
|--------|--|
| `a`, `b` | vertices; the next edge starts at `b` |
| `oppositeEdge`, `oppositeFace` | the neighbour across the edge; -1 on a border (42% of edges) |
| `data` | in edges of class version 2, 1 on borders and 0 inside, apart from 11,196 borders with 0; always 0 in version 3 |
| `flags`, `vertexClearance` | always 4, -1 |
| `cutInfo` | always 255. Only in class version 3 |
| `oppositeSectionUid` | always 0 |

Two faces, one each in 0.179.12's `nd_gnarled_forest.hkt` and an internal build's
`nd_nj_Monastery.hkt`, have edges that do not join up. `hkai_face_is_closed` tells.

## hkaiDirectedGraphExplicitCost

One node per cluster of faces, with a position, and an edge in each direction between
clusters that touch: in all 80 files these are exactly the pairs of clusters with
neighbouring faces. `cost` is the same both ways and usually more than the straight
distance; in 104 edges it is the largest float. `flags` (class version 1 edges) is always 0
and `externalEdges` is empty. `sectionUid` differs from file to file and looks like leftover
memory.

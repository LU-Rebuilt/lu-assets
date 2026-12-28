# HKX Converters

Conversion utilities between HKX and other formats:

| File | Description |
|------|-------------|
| `nif_to_hkx.h/cpp` | Convert NIF mesh geometry → HKX collision data (ExtendedMesh; it cannot build MOPP code) |
| `hkx_geometry.h/cpp` | Extract world-space triangle meshes from parsed HKX data: `extractGeometry` takes everything in the file at its stored size, for viewing and export; `extractCollision` only what the client collides with, the rigid bodies of the first physics system in `hkpPhysicsData`, with the convex radius added to boxes, hulls and cylinders (`extractCollisionShapes`: the same, one mesh per shape) |

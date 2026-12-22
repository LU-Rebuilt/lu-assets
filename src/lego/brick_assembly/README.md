# Brick Assembly

Converts LXFML brick models into renderable geometry with material colors.

## Shared source geometry

COP2 and [Content Collision Tools](https://github.com/LU-Rebuilt/cct) use
`brick_definition.h` independently. Pass source bytes and the caller's byte limit
to `brick_xml` for LXF extraction and XML checks, then use `placed_bricks` for
static placements. Preserve the original bytes separately for editing.

`brick_definition` reads a design's XML from the caller's brickdb.zip buffer.
Cache the decoded definition per design within a job. `brick_colliders` reads
authored boxes and spheres from Collision. `brick_connectors` reads attachment
sites from Connectivity. A box stores half-extents in its own axes. Compose
`bone_transform(bone).compose(collider.frame)` to place it in model coordinates.
The caller owns material selection, pet recognition and collision policy.

## Pipeline

```
LxfmlFile → assemble_lxfml(lxfml, loader) → AssemblyResult
                                   ↑
                        BrickGeometryLoader callback
                        (loads .g files by designID)
```

1. Iterates each brick in the LXFML model
2. Calls the loader callback to get `.g` geometry for each brick's design ID
3. Applies the brick's 4x4 transform matrix to all vertices and normals
4. Looks up the brick's material ID → RGBA color via `brick_color_lookup()`
5. Produces one `AssembledBrick` per brick with world-space vertices

## API

| Function | Description |
|----------|-------------|
| `assemble_lxfml(lxfml, loader)` | Assemble full model → `AssemblyResult` with per-brick meshes |
| `brick_color_lookup(material_id)` | LEGO material ID → `BrickColor`, linear RGBA |
| `brick_material(material_id)` | The same material as the client stores it: sRGB, alpha, type |

## Color Database

`brick_colors` is `Materials.xml` of 1.10.64's `res/brickdb.zip`, the file the client loads
(`0x95cec9`, `0x959b20`): 165 materials with 8-bit sRGB color, alpha (150 for the transparent
ones, 255 for the rest) and type. "Steel" is IDs 145 to 150, 168 and 298; 129 is
glitter, and the rest is plastic. The CDClient's `BrickColors` table holds 53 of these colors, nearly all within 3
levels of this file.

An ID that is not in the file gives white, as in the client (`0xb75f32`, and the brick library's
own default at `0x908d00`). 236 parts in 1.10.64's models have material 0, which is such an ID.

## References

- [lu-toolbox](https://github.com/Squareville/lu-toolbox) — assembly pipeline
- [NexusDashboard](https://github.com/DarkflameUniverse/NexusDashboard) — LXFML rendering pipeline reference

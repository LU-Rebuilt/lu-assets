# Brick connectivity

`brick_graph` infers connections from placed parts and the client's
primitive definitions. It uses the part transforms directly, so it works
without saved joint records. Each part needs a unique refID and one bone.

```cpp
using namespace lu::assets;
auto graph = brick_graph(file, [&](int design) {
    return brick_connectors(brick_definition(archive, design, max_bytes));
}, {max_sites, max_comparisons, cancel});
```

The lookup runs once per design per graph. The result includes isolated
parts. Each edge indexes two entries in `sites`, which hold the part refID
and connector in model coordinates. Two parts can share several connections.
Use attachment edges for connected components. Contact edges describe
gear and rail contact and do not hold an assembly together.

| Family | Match at the supplied pose |
|---|---|
| Custom2DField | Stud and receiving cell with matching normals and seating depth |
| Axel | Compatible socket and shaft with overlapping segments on the same axis |
| Hinge | Complementary types with a common pivot and aligned axes |
| Fixed | Complementary types with a common origin and the required axes |
| Ball | Complementary types with a common center |
| Slider | Complementary types with overlapping segments and matching tangents |
| Gear | External parallel gears with matching pitch and tangent pitch circles |
| Rail | Wheel site on a straight track with matching up and travel axes |

Positions use LXFML units. One stud is 0.8 units. Center and axis comparisons
use the existing 0.02 tolerance. Stud centers may differ by less than 0.04
overall, with less than 0.02 along the normal. The same site limit bounds
the edge count. Cancellation, invalid input and exhausted limits throw
instead of returning a partial graph.

The rules are inferred from primitive definitions and authored placements.
They do not reproduce every placement restriction in the editor. The graph
does not check collision, insertion paths, motion limits, tooth phase or
bevel gear engagement. It does not assign animation roles.

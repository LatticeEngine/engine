# Models of the sandbox

One model of each format that `lattice_add_motifs` reads (ADR-0026).

| Files | Author | License | Source |
|---|---|---|---|
| `Car.glb` | made for Lattice | the one of Lattice | |
| `Spot.obj`, `Spot.mtl`, `Spot.png` | Keenan Crane | public domain (CC0) | https://www.cs.cmu.edu/~kmcrane/Projects/ModelRepository/ |
| `Fern.fbx`, `fern_02_*` | Rob Tuytel, Rico Cilliers (Poly Haven) | public domain (CC0) | https://polyhaven.com/a/fern_02 |

What was changed:

- **Spot**: `spot_quadrangulated.obj`, with its material and smooth normals (`mtllib`, `usemtl` and `s 1` at the start). The archive
  has no `.mtl`.
- **Fern**: `fern_02_1k.fbx`, with the links to its four images, which the original does not have. Its roughness and its relief are
  the `.jpg` files of the same page.

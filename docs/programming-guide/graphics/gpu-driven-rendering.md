# GPU-driven meshes

The CPU does not record draw calls for objects. It finds the spatial batches that a view can see and uploads their IDs. Compute
shaders then choose instances, levels of detail and meshlets, and write the commands for the mesh shaders. There are no
amplification shaders.

The code is in `Graphics/Scene/GpuMeshWorkBuilder.h`, `Graphics/Scene/Culling.h` and `Shaders/Passes/MeshPass`.

## Steps

For each view and phase:

1. **Instance culling.** Bounds are tested against the frustum and an LOD is selected. If occlusion culling is on, the
   survivors are tested against the depth pyramid in a second, indirect pass.
2. **Bucketing.** The instances of each pass are counted, scanned and scattered into one bucket per pipeline, as chunks of 32
   meshlets.
3. **Meshlet culling.** Meshlets are tested against the frustum and then against the depth pyramid. Survivors are appended
   to the list of their bucket.
4. **Command construction.** Each bucket gets indirect mesh shader dispatches of at most 65,535 meshlets. A mesh shader group
   reads one meshlet from the list.

## Levels of detail

The coarsest resident LOD is selected whose simplification error covers less than a threshold on screen, one pixel by default.
A mesh group lists all of its LODs and the most detailed one that is resident. So streaming only changes what can be
selected.

The visibility buffer stores the LOD with the primitive. Later passes therefore read exactly the geometry that was
rasterized.

## Two-phase occlusion culling

1. The *early* phase draws the instances and meshlets that were visible in the previous frame.
2. A depth pyramid is built from the result.
3. The *late* phase tests everything against the pyramid, draws what the early phase missed, and records what is visible
   for the next frame.

An object that appears is thus drawn in the same frame. The recorded meshlet bits belong to one LOD; when the LOD changes, the
late phase tests all meshlets of the instance.

The pyramid treats the depth target as if it were padded to a power of two on each axis. Every texel then covers exactly four
texels of the level above.

*Freezing* culling keeps the camera and the pyramid of one frame, so that you can fly around and look at what was culled, see
[Rendering tools](../../user-guide/rendering-tools.md#culling).

## Batches

The scene is an octree of batches with at most 16,384 instances. A batch owns a range of a member table; its row ID is
stable, and rows of destroyed batches are reused. Changes mark a batch as dirty, and an update visits only dirty batches.

`TryReallocateRows` of the generated tables grows a range in place if its allocation size allows it. Otherwise
allocate a new range and copy. A failed call leaves the old range unchanged.

## Routing materials

Each material technique has a role, and a pass selects the instances whose draw tags it handles. Techniques declare their
render target formats and pipelines are created from the declaration. A pass never overrides a format. See
[Materials and shaders](materials.md#techniques).

## Limits

- GPUs need mesh shaders, and Turing, RDNA2 or later is the target.
- Compute groups of 32 and 256 threads and ranges of at most 65,535 groups per dimension are assumed.

## Statistics

Each view counts the tested, culled and drawn instances, meshlets and triangles. The numbers are read back a few frames
later and shown in the Rendering window and by `rendering.stats()`.

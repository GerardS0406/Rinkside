# Native Metal 4 Direct

## Verification plan

Use the Direct command reader and game-local shader inventory on a Metal 4 device.
Keep all data derived from the player's game under the ignored build directory.

| Possible failure | Observable check |
| --- | --- |
| Wrong device or unexpected graphics dependency | Require a Metal 4 queue and compiler. Check the linked libraries and report the device. |
| Missing game, mismatched shader hashes, or partial shader inventory | Check the count against the shipped list and fail an incomplete run. |
| Unsupported guest shader, swapped stages, invalid interpolators or texture bindings | Convert both stages, link each real pipeline on the GPU, report the failing shader pair and error. |
| Pipeline reused with a different sample count, blend mode or color mask | Include all Direct pipeline fields in the key. Verify the full list twice, with zero additional compilations on the second pass. |
| Wrong attachment format, channel order, command submission, residency or completion | Submit an offscreen draw, wait with a deadline and compare pixel values including a masked channel. |
| A synthetic test passes while a real match is wrong | Keep this path outside the launcher until a captured game draw and a full CPU vs. CPU match agree with the original renderer. |

For the textured draw, check tiled addressing, byte order, vertical orientation,
sampling at pixel centers and stale texture contents after reusing the same
guest address. Use a different color pattern on each frame, mask no channels
and compare every pixel after the three-slot queue has wrapped twice.

For geometry, alternate automatic triangle strips and indexed triangle lists.
Read 16-bit and 32-bit big-endian indices from the same guest address and
exercise a nonzero base vertex. Verify both triangle interiors and the shared
edge against the same reference image. Reject a guest index range that extends
past the buffer before reading it.

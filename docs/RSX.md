# RSX

`rsx.c` reads the FIFO between GET and PUT, with jumps, calls, returns and non-incrementing packets, keeps the register state and fetches vertices. `rsx_shader.c` decodes vertex and fragment microcode into one intermediate form used by both backends. `rsx_texture.c` knows the texture layouts and formats.

| Backend | Files | Role |
| --- | --- | --- |
| Software | `rsx_raster.c` | Reference. Interprets the microcode, splits large draws over the cores |
| GPU | `rsx_gpu.c`, `rsx_spirv.c`, `gpu_drako.c` | Microcode becomes SPIR-V, UAM2 turns it into DKSH, Drako3D draws |

`rsx_gpu.c` keeps color and depth surfaces and textures in GPU images and synchronizes them with guest memory at semaphores, transfers and flips. It works on the small interface of `include/gpu.h`. The host tests implement that interface with Vulkan, so everything above it is exercised without a console.

## GPU backend on the console

It needs a build with `WITH_DRAKO3D=1`, which `package-050.sh` does. Shaders are looked up as `shaders/<key>.dksh`:

1. The package carries the ones of the bundled programs, compiled with the `uam2` command.
2. A build with `WITH_UAM2=1` compiles new ones on the console on a thread of its own and stores them. Meanwhile their draws use the software backend. Each title keeps a list of the shaders it used, and they are loaded before its first frame the next time. Packs of shaders can be exported and imported. See [UAM2](UAM2.md).
3. Without it, the SPIR-V goes to `shaders/pending` and those draws use the software backend. Compile them on the computer with `tools/compile_shaders.sh pending shaders` inside the toolchain container and copy the results back.

The report says how many draws went through each path and why. This backend has been compiled for the console and compared under Vulkan. **It has not run on Switch 2 hardware yet.**

## Implemented

Depth and stencil with both faces, blending with every factor and equation, alpha test, culling, scissor, polygon offset, depth clamp, fog, flat and two-sided color, up to four targets, ten surface formats, swizzled surfaces, points and lines, quads and restart indices, 2D, 3D and cube textures, DXT, mipmaps, border color, remap, occlusion counts, NV0039, NV3089, NV308A and NV309E transfers.

All sixteen logic operations work in both backends. Point sprites, lines and draws that sample their own target use the software backend. Not implemented: multisampling, polygon modes other than fill, depth comparison textures, indirect vertex branches, fragment subroutine calls and `cellResc`. They stop the title with the reason and the register values.

## Presentation

| Path | When | What happens |
| --- | --- | --- |
| Direct | GPU backend, *Presentación: Directa* | The render target itself is drawn to the swapchain image, with the overlay blended on top. No pixel passes through the CPU |
| Scaled | GPU backend with FSR 1 | Two passes of the GPU, EASU and RCAS, between the render target and the swapchain. No pixel passes through the CPU |
| Copy | Software backend, or a frame the CPU changed | The finished frame is read from guest memory, scaled and uploaded |

Two or three swapchain images. Up to two frames in flight, separated by fences. The report counts frames per path and the time spent in each.

## Resolution

Internal resolution scales the surfaces of the GPU backend from 50 to 150 % of the guest size (360p to 1080p for a 720p title). With *Resolución dinámica* it moves in steps towards 30 or 60 FPS: down after several slow frames, up only after a longer calm period, so it does not oscillate. Output scaling is nearest, bilinear or FSR 1 with adjustable sharpening. With the GPU backend FSR 1 runs as two fragment programs, checked against the CPU version at seven sizes: at most 57 of 8.3 million values differ by more than one step. With the software backend it runs on the CPU and costs about 30 ms per 720p frame on the test computer. No machine learning upscaler is used: homebrew has no documented interface to one.

## Software renderer

It evaluates 2x2 pixels at once with vector types: edges, depth, interpolation, 16-bit float registers and the most frequent instructions. Rows are cut to the span of the triangle, large vertex batches and screen bands are shared by the cores. The results are bit-identical to the version before.

# dlssg-open, native Linux

DLSS Frame Generation on RTX 30-series GPUs for native Linux Vulkan games. The Proton path in the top-level README does not apply to these games. A native game links NVIDIA's NGX SDK and loads `libnvidia-ngx-dlssg.so` itself. No Wine, dxvk-nvapi or vkd3d-proton is in the process.

Status: working in one configuration. Tested 2026-11-13 with a native Vulkan game that uses NGX directly, RTX 3080, driver 615.78.08 (`nvidia-open`), DLSS-G runtime 310.9.16, at 2048x1152 and 3840x2160, 2X. Checked from the game's log and the layer's log. No other GPU, driver, runtime or game is tested.

## How it works

The Linux runtime has the same layout as the Windows one. It holds 71 fatbins with LZ4 PTX declared `.target sm_89`, 39 bare `sm_89` ELF cubins for the networks, and an `sm_86` build of each of those 39. Two things stop it on Ampere, and they are not the same two as under Proton.

1. **NVML shim** (`nvml_shim.c`). NGX's core, `libnvidia-ngx.so`, takes the GPU architecture from `nvmlDeviceGetArchitecture`. The frame generation runtime declares Ada as its minimum, and the core refuses it: `snippet is using newer GPU arch 190 > 170`. The shim is a `libnvidia-ml.so.1` that is found first in `LD_LIBRARY_PATH`. It depends on the driver's real library by absolute path, so every other NVML call goes there unchanged. It answers only `nvmlDeviceGetArchitecture`, and by default only for NGX's core and the frame generation runtime. DLSS Super Resolution sees the real GPU and keeps its own Ampere kernels.

2. **Vulkan layer** (`cubin_layer.cpp`, `VK_LAYER_DLSSG_OPEN_cubin`). On native Vulkan NGX gives its kernels to the driver through `VK_NVX_binary_import`. The layer sits on `vkCreateCuModuleNVX` and applies the two rewrites of `patches/dxvk-nvapi-ampere-dlssg.patch`: the PTX `.target` literal of a fatbin is rewritten to your SM, and a bare `sm_89` cubin is replaced by its `sm_86` twin. The rewrite functions are the patch's own code.

Two differences from the patch:

- NGX loads its runtimes from a memfd copy, so there is no file to read. The layer builds the twin index from the runtime's mappings in the process.
- A fatbin that already has an entry for the real GPU is passed through untouched. The patch retargets it.

Nothing of NVIDIA's is in this folder. The runtime is not modified on disk. The driver is not modified. The shim is loaded in front of one driver library and changes one answer.

## Build

```
make -C native
```

Needs a C and a C++ compiler and the Vulkan headers. The build finds the driver's 64-bit `libnvidia-ml.so.1`. Set `REAL_NVML=<absolute path>` if it is in another place.

## Run

```
native/dlssg-open-run <game> [arguments]
```

The script sets these, then starts the game:

| Variable | Value | Purpose |
|---|---|---|
| `LD_LIBRARY_PATH` | `native/out` first | The NVML shim is found before the driver's library |
| `VK_ADD_LAYER_PATH`, `VK_INSTANCE_LAYERS` | `native/out`, `VK_LAYER_DLSSG_OPEN_cubin` | The layer is loaded |
| `DLSSG_OPEN_GPU_ARCH` | `AD100` | The architecture NGX is told |
| `DLSSG_OPEN_RETARGET_SM` | `86` | The SM the kernels are rewritten to |

Without `DLSSG_OPEN_GPU_ARCH` and `DLSSG_OPEN_RETARGET_SM` both parts do nothing.

Optional:

- `DLSSG_OPEN_GPU_ARCH_CALLERS`: the callers that get the override, by the start of their file name. Default `libnvidia-ngx.so,libnvidia-ngx-dlssg.so`. `all` is every caller.
- `DLSSG_OPEN_LOG=1` or `DLSSG_OPEN_LOG_PATH=<file>`: log every architecture answer, retarget and substitution.
- `DLSSG_OPEN_DUMP_DIR=<folder>`: write every uploaded cubin and fatbin there.

The game must be built with NGX frame generation and must have the frame generation runtime in a folder NGX searches. A game that starts through a launcher can reset `LD_LIBRARY_PATH`. Start the game binary itself in that case.

## Check without a game

`probe/ngx_probe.cpp` asks NGX for frame generation without a window, makes the feature and evaluates it three times. It needs NVIDIA's DLSS SDK (`include/` and `lib/libnvsdk_ngx.a`), which is NVIDIA's and is not in this repository.

```
make -C native probe NGX_SDK=<sdk folder>
native/dlssg-open-run native/out/ngx_probe <folder with libnvidia-ngx-dlssg.so.*> eval
```

Without the script the probe reports `FrameGeneration_Available=0`. With it the probe reports `1` and three evaluations.

## Known limits

- The runtime reports one made frame between two rendered frames. 3X and 4X are not available.
- Frame generation needs GPU memory of its own. On a 10 GB card with other programs on the GPU, NGX failed to make the feature with its out-of-memory result until those programs were closed.
- Turing is untested. `DLSSG_OPEN_RETARGET_SM=75` is the value to try.
- Runtimes other than 310.9.16 are untested. A runtime with encrypted PTX cannot be retargeted.

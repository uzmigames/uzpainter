//! UzPainter build (`docs/architecture/13-engine-integration.md` §4.2).
//!
//! `zig build` builds `uzrendercore`, the vendored UzEngine render core
//! (`thirdparty/uzengine-render-core/`, local modifications in its `MODIFICATIONS.md`) as a static
//! library, the native tests of those modifications and `UzPainter.exe`. Steps:
//!
//! - `zig build render-core`  the static library only (`zig-out/lib/uzrendercore.lib`)
//! - `zig build native-tests` the test executable with `dxcompiler.dll` and the
//!   Agility SDK's `D3D12\D3D12Core.dll` beside it (`zig-out/bin/`)
//! - `zig build painter`      `UzPainter.exe` (`src/`, the render core and libc++ linked
//!   statically) with the same run-time files plus Embree's `embree4.dll` and `tbb12.dll` and
//!   the Visual C++ runtime they import, and the embedded CPython: the embeddable package
//!   (`python313.dll`, `python313.zip`, ...), `python313._pth` and the pinned wheels unpacked into
//!   `Lib/site-packages/` (`zig-out/bin/`, the one-folder layout of `13-engine-integration.md` §5),
//!   and `capabilities.json`
//! - `zig build capabilities` the capability manifest `zig-out/bin/capabilities.json`, generated
//!   by `tools/capabilities/generate_capabilities.py` (Python on PATH, or `-Dpython=<exe>`)
//! - `zig build probe-tests`  `uzp-probe-tests.exe`, the native tests of the `selftest` probe
//!   decisions (`tests/native/selftest_probes_test.cpp`)
//! - `zig build render-tests` `uzp-render-tests.exe`, the native tests of the render layer
//!   (`src/render/`, `tests/render/render_core_test.cpp`) with the DX run-time files beside it
//! - `zig build normal-prototype` `uzp-normal-prototype.exe`, the Phase 0 tangent-frame
//!   prototype of the normal-convention fixture (`src/prototype/`, mikktspace, spng, zlib)
//! - `zig build uzp-core`     the document model as a static library (`zig-out/lib/uzp_core.lib`,
//!   `src/uzp_core/`): no render layer, no render core, no GPU
//! - `zig build uzp-core-tests` `uzp-core-tests.exe`, the native tests of the document model and
//!   the canonical manifest (`src/uzp_core/`, `tests/uzp_core/uzp_core_test.cpp`)
//! - `zig build uzp-core-transaction-tests` `uzp-core-transaction-tests.exe`, the native tests of
//!   transactions, operation records and name addressing (`tests/uzp_core/transaction_test.cpp`)
//! - `zig build bake-feasibility-tests` `uzp-bake-feasibility-tests.exe`, the native tests of the
//!   CPU baker feasibility slice (`src/bake/` on Embree, `tests/bake/bake_feasibility_test.cpp`)
//!   with `embree4.dll`, `tbb12.dll` and the Visual C++ runtime beside it
//! - `zig build evaluator-tests` `uzp-evaluator-tests.exe`, the native tests of the compositor's
//!   tile DAG, cache, admission, templates and kernels (`src/evaluator/`,
//!   `tests/evaluator/evaluator_test.cpp`) with the DX run-time files and `assets/templates/`
//!   beside it
//! - `zig build export-tests` `uzp-export-tests.exe`, the native tests of the export plan
//!   compiler (`src/export/`, `tests/export/export_test.cpp`) with `assets/templates/` and
//!   `assets/export-presets/` beside it
//! - `zig build uzp-texture-tests` `uzp-texture-tests.exe`, the native tests of the UzEngine
//!   texture path (`uzp_texture.lib`: the BC encoder adapter over etcpak, the mip chains and the
//!   `.uztexture` writer of `src/export/`; `tests/export/texture_test.cpp`), CPU only
//! - `zig build uzp-store`   the project store as a static library (`zig-out/lib/uzp_store.lib`,
//!   `src/store/` with SQLite and zstd); `zig build uzp-store-tests` `uzp-store-tests.exe`, its
//!   native tests with the test-only fault hooks (`tests/store/store_test.cpp`);
//!   `zig build uzp-store-save-tests` `uzp-store-save-tests.exe`, the save, retention, compaction
//!   and lock tests (`tests/store/save_test.cpp`); `zig build uzp-store-inspect-tests`
//!   `uzp-store-inspect-tests.exe`, the inspect, export-bundle and census tests
//!   (`tests/store/inspect_test.cpp`); `zig build uzp-store-settle-tests`
//!   `uzp-store-settle-tests.exe`, the settling evidence of 09 §7 end to end
//!   (`tests/store/settle_test.cpp`); `UzPainter.exe` links the store for its `inspect`,
//!   `export-bundle` and `store-census` commands
//! - `zig build mesh-tests`   `uzp-mesh-tests.exe`: the mesh importers (`src/mesh/` with ufbx,
//!   fastgltf and simdjson, the static library `uzp_mesh`, with the MikkTSpace tangents and the
//!   certificate) and their native tests (`tests/mesh/mesh_test.cpp`), plus
//!   `uzp-normal-bake.exe`, the normal-convention bake over the production tangent frames
//!   (`tests/mesh/normal_bake.cpp`) and `uzp-mesh-reload-tests.exe`, the mesh reload
//!   (`tests/mesh/reload_test.cpp`)
//! - `zig build uv-tests`     `uzp-uv-tests.exe`: the `uv` verb alone (`src/uv/`), for
//!   `tests/uv/test_uv_cli.py`, with Embree beside it, CPU only
//! - `zig build surface-tests` `uzp-surface-tests.exe`: the `masks` verb alone (`src/surface/`),
//!   for `tests/surface/`, CPU only
//! - `zig build eyes-tests` `uzp-eyes-tests.exe`: the `eye` verb alone (`src/eyes/`), for `tests/eyes/`, CPU only
//! - `zig build detail-tests` `uzp-detail-tests.exe`: the `detail` verb alone (`src/detail/`), for `tests/detail/`, CPU only
//!
//! - `zig build preview-tests` `uzp-preview-tests.exe`, the native tests of the preview viewport
//!   (`src/preview/`, `tests/preview/preview_test.cpp`): display transform, environment
//!   precomputation, the hand-over buffer and the `painter_viewport` regression goldens, with the DX
//!   run-time files beside it
//!
//! - `zig build pyapi-tests` `uzp-pyapi-tests.exe`, the script runner of the native Python API
//!   tests (`src/python/`, `tests/python/`; the host of `UzPainter.exe run`) with the embedded
//!   CPython, `assets/templates/`, `assets/export-presets/` and `capabilities.json` beside it
//!
//! Every include and library path is inside this repository. Windows system headers and import
//! libraries come from the MinGW-w64 files bundled with the pinned Zig release; nothing refers
//! to a UzEngine checkout, `runtime.lib` or a submodule.
//!
//! Every executable and library compiles one generated stamp source carrying a digest of the files
//! under its source and include roots (`native_input_key.zig`, decision 394), so a header-only
//! edit cannot leave a stale binary in the cache.

const std = @import("std");
const builtin = @import("builtin");
const native_input_key = @import("native_input_key.zig");

/// The pinned Zig release. `build.zig.zon` declares the same version as `minimum_zig_version`;
/// this check refuses newer releases as well.
const pinned_zig: std.SemanticVersion = .{ .major = 0, .minor = 15, .patch = 2 };

comptime {
    if (builtin.zig_version.order(pinned_zig) != .eq) {
        @compileError("UzPainter builds with Zig 0.15.2 only; this is Zig " ++ builtin.zig_version_string);
    }
}

const core_root = "thirdparty/uzengine-render-core";

/// Language level and defines of the vendored core. The profiling defines (`TRACY_ENABLE`,
/// `UZ_PROFILING_ENABLED`) stay undefined, so the profiling macros and Tracy's GPU headers
/// compile to stubs and no Tracy client is linked (`13-…` §2.2). spdlog takes UTF-16 file names
/// (`SPDLOG_WCHAR_FILENAMES`), so the render core's log file can be at any path (UZP-MOD-010).
const cxx_flags = [_][]const u8{ "-std=c++23", "-DSPDLOG_COMPILED_LIB", "-DSPDLOG_WCHAR_FILENAMES" };

/// `dx12_d3d12ma.cpp` includes `D3D12MemAlloc.cpp`; like UzEngine's build it is compiled
/// without the undefined-behaviour sanitizer that Zig enables in Debug builds.
const d3d12ma_flags = cxx_flags ++ [_][]const u8{"-fno-sanitize=undefined"};

/// The translation units of the vendored subset (MANIFEST.json) compiled into the library,
/// relative to `core_root`. Two are listed separately: `dx12_d3d12ma.cpp` for its flags, and
/// `agility_export_source`. No DX11, Metal, engine-config or CVar source exists in the subset.
const core_sources = [_][]const u8{
    "engine/assertions/engine_assert.cpp",
    "engine/logging/log.cpp",
    "engine/math/mat4.cpp",
    "engine/math/quaternion.cpp",
    "engine/math/transform.cpp",
    "engine/math/vector2.cpp",
    "engine/math/vector3.cpp",
    "engine/math/vector4.cpp",
    "engine/paths/paths.cpp",
    "engine/profiling/profiler.cpp",
    "engine/rhi/dx12/dx12_buffer_creation.cpp",
    "engine/rhi/dx12/dx12_command_list.cpp",
    "engine/rhi/dx12/dx12_descriptor_allocator.cpp",
    "engine/rhi/dx12/dx12_device.cpp",
    "engine/rhi/dx12/dx12_fence.cpp",
    "engine/rhi/dx12/dx12_gpu_breadcrumbs.cpp",
    "engine/rhi/dx12/dx12_gpu_profiler.cpp",
    "engine/rhi/dx12/dx12_guids.cpp",
    "engine/rhi/dx12/dx12_pso_creation.cpp",
    "engine/rhi/dx12/dx12_swapchain.cpp",
    "engine/rhi/dx12/dx12_texture_creation.cpp",
    "engine/rhi/rhi_config.cpp",
    "engine/rhi/rhi_factory.cpp",
    "engine/rhi/vulkan/vulkan_command_list.cpp",
    "engine/rhi/vulkan/vulkan_device.cpp",
    "engine/rhi/vulkan/vulkan_fence.cpp",
    "engine/rhi/vulkan/vulkan_gpu_profiler.cpp",
    "engine/rhi/vulkan/vulkan_resources.cpp",
    "engine/rhi/vulkan/vulkan_swapchain.cpp",
    "engine/shader/shader_cache.cpp",
    "engine/shader/shader_compiler.cpp",
    "engine/shader/shader_reflection.cpp",
    "platform/windows/crash_handler.cpp",
    "platform/windows/file_system.cpp",
    "platform/windows/input.cpp",
    "platform/windows/platform_window.cpp",
    "platform/windows/stack_walker.cpp",
};

/// On Linux (decision 443) the core has no DX12 backend, and UzPainter's own `src/platform/linux/`
/// implements the headers of its `platform/windows/`; `input.cpp` serves both.
const linux_core_excluded = [_][]const u8{ "engine/rhi/dx12/", "platform/windows/" };
const linux_platform_sources = [_][]const u8{ "crash_handler.cpp", "file_system.cpp", "platform_window.cpp", "stack_walker.cpp" };

/// Exports `D3D12SDKVersion` and `D3D12SDKPath` (the `D3D12` subfolder). The D3D12 loader
/// reads these exports from the executable only, so this file is compiled into each
/// executable, never into the library (as in UzEngine's build).
const agility_export_source = "engine/rhi/dx12/dx12_agility.cpp";

/// Include directories of the vendored core, relative to `core_root`: the folders its quoted
/// includes name (UzEngine's `engine_include_dirs` reduced to the vendored subset).
const core_include_dirs = [_][]const u8{
    ".",
    "engine/logging",
    "engine/assertions",
    "engine/profiling",
    "engine/math",
    "engine/rhi",
    "engine/shader",
    "engine/paths",
    "platform/windows",
    "engine/rhi/dx12",
    "engine/rhi/vulkan",
};

/// Third-party include directories in search order (`tools/vendoring/thirdparty.py`,
/// `build_include_dirs`). DirectX-Headers precede the Agility SDK headers, which they shadow.
const thirdparty_include_dirs = [_][]const u8{
    "thirdparty/spdlog/include",
    "thirdparty/tracy/public",
    "thirdparty/directxmath/Inc",
    "thirdparty/spirv-reflect",
    "thirdparty/spirv-reflect/include",
    "thirdparty/vulkan-headers/include",
    "thirdparty/volk",
    "thirdparty/vma/include",
    "thirdparty/d3d12ma/include",
    "thirdparty/d3d12ma/src",
    "thirdparty/directx-headers/include",
    "thirdparty/directx-headers/include/directx",
    "thirdparty/agility/build/native/include",
    "thirdparty/dxc/inc",
};

/// spdlog is compiled as a library (`SPDLOG_COMPILED_LIB`) with its bundled {fmt}.
const spdlog_sources = [_][]const u8{
    "async.cpp",
    "bundled_fmtlib_format.cpp",
    "cfg.cpp",
    "color_sinks.cpp",
    "file_sinks.cpp",
    "spdlog.cpp",
    "stdout_sinks.cpp",
};

/// UzPainter's own C++ sources, relative to `src/`, compiled into `UzPainter.exe`.
const app_sources = [_][]const u8{
    "selftest/harness.cpp",
    "selftest/hardware_slice.cpp",
    "selftest/png16.cpp",
    "selftest/embree_stage.cpp",
    "selftest/probe_report.cpp",
    "selftest/probes.cpp",
    "selftest/dx12_probes.cpp",
    "selftest/vulkan_probes.cpp",
    "selftest/vulkan_slice.cpp",
    "selftest/cpython_stages.cpp",
    "python/interpreter.cpp",
    "python/uzpainter_module.cpp",
};

/// The native Python API (`src/python/`, phase1.19_pyapi-native-module; `uzpainter_module.cpp` and
/// `interpreter.cpp` are in `app_sources`), relative to `src/`: compiled with `-Werror` into
/// `UzPainter.exe` and into `uzp-pyapi-tests.exe`.
const pyapi_sources = [_][]const u8{
    "python/assets3d_guard.cpp",
    "python/bind_baking.cpp",
    "python/bind_color.cpp",
    "python/bind_core.cpp",
    "python/bind_diagnostics.cpp",
    "python/bind_display.cpp",
    "python/bind_export.cpp",
    "python/bind_layerstack.cpp",
    "python/bind_misc.cpp",
    "python/bind_project.cpp",
    "python/bind_resource.cpp",
    "python/bind_surface.cpp",
    "python/bind_textureset.cpp",
    "python/capabilities.cpp",
    "python/capture.cpp",
    "python/diagnostics.cpp",
    "python/dispatcher.cpp",
    "python/display.cpp",
    "python/edits.cpp",
    "python/errors.cpp",
    "python/evaluation.cpp",
    "python/jobs.cpp",
    "python/layer_maps.cpp",
    "python/material_tone.cpp",
    "python/paint_plan.cpp",
    "python/palette.cpp",
    "python/project_cli.cpp",
    "python/recipe.cpp",
    "python/review.cpp",
    "python/run.cpp",
    "python/script.cpp",
    "python/session.cpp",
    "python/smart_preset.cpp",
    "python/stack_sync.cpp",
};

/// The supervisor and worker roles (`src/supervisor/`, phase2.1_supervisor-ipc-worker), relative to
/// `src/`: compiled with `-Werror` into `UzPainter.exe`. `fault_hooks.cpp` is empty unless
/// `UZP_WORKER_FAULT_HOOKS` is defined, which only a Debug build does (decision 120).
const supervisor_sources = [_][]const u8{
    "supervisor/fault_hooks.cpp",
    "supervisor/image_block.cpp",
    "supervisor/ipc.cpp",
    "supervisor/pipe.cpp",
    "supervisor/supervisor.cpp",
    "supervisor/tools.cpp",
    "supervisor/typed_tools.cpp",
    "supervisor/worker.cpp",
};

/// UzPainter's render layer over the vendored RHI (`src/render/`, P1-CORE), relative to `src/`:
/// compiled into `UzPainter.exe` and into `uzp-render-tests.exe`.
const render_sources = [_][]const u8{
    "render/backend.cpp",
    "render/bindless.cpp",
    "render/capabilities.cpp",
    "render/device.cpp",
    "render/dilation.cpp",
    "render/disk_cache.cpp",
    "render/engine_thread.cpp",
    "render/image_pass.cpp",
    "render/kernel_bindings.cpp",
    "render/kernel_cache.cpp",
    "render/mips.cpp",
    "render/ray_query.cpp",
    "render/resample.cpp",
    "render/texture_readback.cpp",
    "render/uv_raster.cpp",
    "render/vulkan_backend.cpp",
    "render/vulkan_kernels.cpp",
    "render/vulkan_qualification.cpp",
    "render/xxhash64.cpp",
};
/// The preview viewport (`src/preview/`, phase2.1_preview-viewport-window), relative to `src/`: the
/// `painter_viewport` pass with its environment precomputation and display transform, compiled
/// with `evaluator_flags` (no contraction, so the CPU precomputation is one IEEE operation per
/// step) into `UzPainter.exe` and into `uzp-preview-tests.exe`.
const preview_sources = [_][]const u8{
    "preview/display_transform.cpp",
    "preview/environment.cpp",
    "preview/viewport.cpp",
    "preview/visibility.cpp",
};
/// The viewport scene of a published frame (`src/preview/scene.cpp`), relative to `src/`: shared
/// by the preview window and the `painter_viewport` capture (`python/capture.cpp`), so compiled
/// into `UzPainter.exe` and into `uzp-pyapi-tests.exe`.
const preview_scene_sources = [_][]const u8{
    "preview/scene.cpp",
};
/// The preview window, its thread, its evaluation and `UzPainter.exe --preview`, and the pictures of
/// a painted model `UzPainter.exe look` (`src/preview/`),
/// relative to `src/`: `UzPainter.exe` only (they read the evaluator and the session).
const preview_host_sources = [_][]const u8{
    "preview/preview.cpp",
    "preview/evaluation.cpp",
    "preview/cli.cpp",
    "preview/look.cpp",
    "preview/look_input.cpp",
    "preview/look_scene.cpp",
    "preview/look_cli.cpp",
};
/// The unwrap and the `uv` verb (`src/uv/UV.md`), relative to `src/`, compiled with `uv_flags`.
const uv_sources = [_][]const u8{
    "uv/piece.cpp",
    "uv/sparse_solver.cpp",
    "uv/seams.cpp",
    "uv/flatten.cpp",
    "uv/island.cpp",
    "uv/visibility.cpp",
    "uv/pack.cpp",
    "uv/check.cpp",
    "uv/parts_file.cpp",
    "uv/unwrap.cpp",
    "uv/files.cpp",
    "uv/cli.cpp",
};
/// The numbers and the contact sheet of a paint review (`src/review/REVIEW.md`), relative to `src/`.
const review_sources = [_][]const u8{
    "review/alphas.cpp",
    "review/accepted.cpp",
    "review/detail.cpp",
    "review/regions.cpp",
    "review/sheet.cpp",
};

/// The maps of an eye and their verb `eye` (`src/eyes/EYES.md`), relative to `src/`, compiled with `uv_flags`: they use
/// the files and the threads of `uv_sources`.
const eyes_sources = [_][]const u8{
    "eyes/noise.cpp",
    "eyes/settings.cpp",
    "eyes/shape.cpp",
    "eyes/sheet.cpp",
    "eyes/iris.cpp",
    "eyes/white.cpp",
    "eyes/eye.cpp",
    "eyes/cli.cpp",
};

/// The shared fine detail and its verb `detail` (`src/detail/DETAIL.md`), relative to `src/`, compiled with `uv_flags`
/// beside `uv_sources` and `surface_sources`.
const detail_sources = [_][]const u8{
    "detail/plan_reader.cpp",
    "detail/plan.cpp",
    "detail/regions.cpp",
    "detail/turn.cpp",
    "detail/material.cpp",
    "detail/detail.cpp",
    "detail/cli.cpp",
};

/// The tools over a mesh's surface and their verbs, `masks` and `transfer` (`src/surface/SURFACE.md`), relative to
/// `src/`, compiled with `uv_flags` beside `uv_sources`.
const surface_sources = [_][]const u8{
    "surface/surface.cpp",
    "surface/nearest.cpp",
    "surface/strand.cpp",
    "surface/grain.cpp",
    "surface/relief.cpp",
    "surface/scatter.cpp",
    "surface/cells.cpp",
    "surface/veins.cpp",
    "surface/masks.cpp",
    "surface/marks.cpp",
    "surface/placing.cpp",
    "surface/stamps.cpp", "surface/panels.cpp", "surface/relax.cpp", "surface/pattern.cpp", "surface/line.cpp",
    "surface/ids.cpp",
    "surface/pairs.cpp",
    "surface/sampling.cpp",
    "surface/transfer.cpp",
    "surface/merge_plan.cpp",
    "surface/merge.cpp",
    "surface/tools.cpp",
    "surface/cli.cpp",
};
/// Warnings are errors in UzPainter's render layer and its tests (never in vendored code).
const own_warning_flags = [_][]const u8{ "-Wall", "-Wextra", "-Werror" };

/// Third-party code only `UzPainter.exe` uses (`tools/vendoring/thirdparty.py`, libraries with
/// `core=False`): include directories in the order of `build_include_dirs(core=False)`, and the
/// C sources of `compiled_sources(core=False)`. Embree contributes headers only: its DLL is loaded
/// at run time. CPython contributes its C API headers and the import library of `python313.dll`
/// (`thirdparty/cpython-dev/`), pybind11 its headers.
const app_thirdparty_include_dirs = [_][]const u8{
    "thirdparty/embree/include",
    "thirdparty/zlib",
    "thirdparty/spng/spng",
    "thirdparty/tinyexr",
    "thirdparty/pybind11/include",
    "thirdparty/stb",
};
const cpython_include_dir = "thirdparty/cpython-dev/include";
const python_import_library = "thirdparty/cpython-dev/libs/python313.lib";
/// The same C API on Linux (decision 443): the headers hold the platform's `pyconfig.h`.
const linux_cpython_include_dir = "thirdparty/cpython-linux/include/python3.13";
const linux_cpython_library = "thirdparty/cpython-linux/lib/libpython3.13.so.1.0";
/// The Xlib and FreeType headers (`platform/linux/x11_api.h`, `platform/linux/posix_text.h`), whose
/// libraries are the system's, loaded at run time; and `WinAdapter.h`, which `dxcapi.h` includes there.
const linux_include_dirs = [_][]const u8{
    "src",
    "src/platform/linux",
    "thirdparty/x11/include",
    "thirdparty/xorgproto/include",
    "thirdparty/freetype/include",
    "thirdparty/dxc-linux/include/dxc",
};
const zlib_sources = [_][]const u8{
    "adler32.c",
    "compress.c",
    "crc32.c",
    "deflate.c",
    "inffast.c",
    "inflate.c",
    "inftrees.c",
    "trees.c",
    "uncompr.c",
    "zutil.c",
};
/// spng without DLL import/export decorations, on zlib (`SPNG_USE_MINIZ` undefined).
const spng_flags = [_][]const u8{ "-std=c11", "-DSPNG_STATIC" };
/// Mikkelsen's reference `mikktspace.c`, vendored unpatched: its `QuickSort` pivot rotate shifts a
/// 32-bit value by 32 when the rotate amount is 0, which the Debug sanitizer traps, so it is
/// compiled without it (`thirdparty/mikktspace/ORIGIN.md`).
const mikktspace_flags = [_][]const u8{ "-std=c11", "-fno-sanitize=undefined" };
/// Include directories of `uzp-normal-prototype.exe` (`src/prototype/`), the Phase 0
/// tangent-frame prototype: mikktspace and the PNG encoder only, no render core.
const prototype_include_dirs = [_][]const u8{
    "thirdparty/mikktspace",
    "thirdparty/zlib",
    "thirdparty/spng/spng",
};
/// The document model (`src/uzp_core/`, `docs/architecture/03-project-model.md`, `04-…` §1,
/// `09-project-file-format.md`), relative to `src/`. No third-party code.
const uzp_core_sources = [_][]const u8{
    "uzp_core/manifest/json.cpp",
    "uzp_core/manifest/sha256.cpp",
    "uzp_core/manifest/manifest.cpp",
    "uzp_core/manifest/recipe.cpp",
    "uzp_core/types/receipt.cpp",
    "uzp_core/types/resource_url.cpp",
    "uzp_core/types/validation.cpp",
    "uzp_core/document/document.cpp",
    "uzp_core/document/nodes.cpp",
    "uzp_core/document/layer_tree.cpp",
    "uzp_core/naming/naming.cpp",
    "uzp_core/operation/operation.cpp",
    "uzp_core/transaction/transaction.cpp",
};
/// Warnings are errors in UzPainter's document model and its tests (never in vendored code).
const uzp_core_flags = cxx_flags ++ [_][]const u8{ "-Wall", "-Wextra", "-Werror" };
/// The CPU baker (`src/bake/`, phase3.1_baker-request-model item 2.1, decisions 302 and 311): the
/// Embree package it is qualified on (`thirdparty/embree/ORIGIN.md`: release 4.4.1, the prebuilt
/// x64 Windows DLL with TBB tasking), pinned here and checked against the loaded device before any
/// bake: `RTC_DEVICE_PROPERTY_VERSION`, the device's `isa=` and `RTC_DEVICE_PROPERTY_TASKING_SYSTEM`
/// (1 = TBB). No fast-math and no contraction, so every float operation of the baker is one IEEE
/// operation whatever the target CPU.
const bake_pins = [_][]const u8{
    "-DUZP_EMBREE_PINNED_VERSION=40401",
    "-DUZP_EMBREE_PINNED_ISA=\"avx2\"",
    "-DUZP_EMBREE_PINNED_TASKING=1",
};
const bake_flags = uzp_core_flags ++ [_][]const u8{
    "-fno-fast-math",
    "-ffp-contract=off",
} ++ bake_pins;
/// The unwrap (`src/uv/`, decision 436): no fast-math and no contraction, so the same mesh gives the
/// same UV on every machine; optimized in a Debug build too, where a creature would take minutes.
const uv_flags = uzp_core_flags ++ [_][]const u8{ "-O2", "-fno-fast-math", "-ffp-contract=off" };
/// The embedder of the authored baking table `assets/defaults/baking.json` (decision 323): every
/// module that compiles `bake/baking_parameters.cpp` adds it through `EmbedInputs` (decision 147).
const bake_catalog_sources = [_][]const u8{"bake/baking_catalog.cpp"};
/// The bake parameter model behind the MCP Baking tools (`src/supervisor/typed_tools.cpp`, item 2.11,
/// decision 323) and `uzpainter_native.baking` (`src/python/bind_baking.cpp`), relative to `src/`: compiled
/// into `UzPainter.exe` and `uzp-pyapi-tests.exe` without Embree or the CPU baker.
const bake_parameter_sources = [_][]const u8{ "bake/bake_request.cpp", "bake/baking_parameters.cpp", "bake/baking_project.cpp" };
/// The CPU baker, its evidence, receipt and publication and the bake job (phase3.3_baker-evidence-
/// publication items 2.5-2.7, decisions 347 and 355), relative to `src/`: compiled with `bake_flags`
/// into `UzPainter.exe` and `uzp-pyapi-tests.exe` beside the parameter model, with
/// `bake/job_session.cpp` (the session's bake job, which `bake_async` and MCP `bake_start` run) and
/// Embree's run-time files beside each. The export's PNG encoder writes the map files.
const bake_job_sources = [_][]const u8{
    "bake/baker.cpp",
    "bake/embree_api.cpp",
    "bake/embree_baker.cpp",
    "bake/ray_reach.cpp",
    "bake/mesh_inputs.cpp",
    "bake/sampling.cpp",
    "bake/id_baker.cpp",
    "bake/position_baker.cpp",
    "bake/world_normal_baker.cpp",
    "bake/opacity_baker.cpp",
    "bake/height_baker.cpp",
    "bake/thickness_baker.cpp",
    "bake/dilation.cpp",
    "bake/production_maps.cpp",
    "bake/bake_accounting.cpp",
    "bake/bake_receipt.cpp",
    "bake/bake_publication.cpp",
    "bake/job.cpp",
    "bake/job_inputs.cpp",
};
/// The compositor (`src/evaluator/`, P1-COMPOSITOR, `04-layer-stack-and-compositing.md` §7),
/// relative to `src/`: compiled into `UzPainter.exe` and into `uzp-evaluator-tests.exe` over the
/// render layer and the document model. Contraction is off so that every float operation of its
/// CPU reference is one IEEE operation, as in its kernels (`src/evaluator/arith.h`).
const evaluator_sources = [_][]const u8{
    "evaluator/admission.cpp",
    "evaluator/arith.cpp",
    "evaluator/cpu_store.cpp",
    "evaluator/dag.cpp",
    "evaluator/diagnostics.cpp",
    "evaluator/error.cpp",
    "evaluator/evaluate.cpp",
    "evaluator/evaluator.cpp",
    "evaluator/geometry_mask.cpp",
    "evaluator/gpu_store.cpp",
    "evaluator/hash.cpp",
    "evaluator/height_to_normal.cpp",
    "evaluator/hwmath.cpp",
    "evaluator/kernelgen.cpp",
    "evaluator/production_effects.cpp",
    "evaluator/production_patterns.cpp",
    "evaluator/production_sources.cpp",
    "evaluator/profile.cpp",
    "evaluator/projection_uv.cpp",
    "evaluator/result_cache.cpp",
    "evaluator/sources.cpp",
    "evaluator/support.cpp",
    "evaluator/surface_raster.cpp",
    "evaluator/templates.cpp",
    "evaluator/texture_unit.cpp",
};
/// The export plan compiler (`src/export/`, P1-EXPORT, `08-export.md` §1, §2, §6), relative to
/// `src/`: compiled with the evaluator into `UzPainter.exe` and into `uzp-export-tests.exe`.
const export_sources = [_][]const u8{
    "procedural/seam.cpp",
    "procedural/asset_library.cpp",
    "procedural/admission.cpp",
    "procedural/snapshot_backend.cpp",
    "procedural/snapshot_request.cpp",
    "procedural/snapshot_source.cpp",
    "procedural/filter_observation_source.cpp",
    "export/cli.cpp",
    "export/config.cpp",
    "export/cook_uzengine.cpp",
    "export/encode.cpp",
    "export/exr_writer.cpp",
    "export/fixed_names.cpp",
    "export/guards.cpp",
    "export/padding.cpp",
    "export/plan.cpp",
    "export/png_writer.cpp",
    "export/tga_writer.cpp",
    "export/preset_aliases.cpp",
    "export/project_export.cpp",
    "export/publish.cpp",
    "export/receipt.cpp",
    "export/uzmat_writer.cpp",
    "export/virtual_maps.cpp",
    "export/write.cpp",
    "export/resize.cpp",
};
/// Test-only fault hooks of the export publication (`src/export/fault.h`): compiled, with
/// `-DUZP_EXPORT_FAULT_HOOKS=1` on every export source, into `uzp-export-tests.exe` only, never
/// into `UzPainter.exe`.
const export_fault_source = "export/fault.cpp";
/// The UzEngine texture path (`src/export/`, phase3.1_uze-uztexture-writer, decision 315),
/// relative to `src/`: the BC encoder adapter, the mip chains and the `.uztexture` writer,
/// compiled with `uzp_core_flags` into `uzp_texture.lib`.
const texture_sources = [_][]const u8{
    "export/bc_encoder.cpp",
    "export/mips.cpp",
    "export/uztexture_writer.cpp",
    "export/dds.cpp",
    "export/cook_dds.cpp",
};
/// etcpak's BC encoders (`thirdparty/etcpak/`, `tools/vendoring/thirdparty.py`), relative to the
/// folder; `Dither.cpp` only because `ProcessDxtc.cpp` references it. `bcdec.c` (the independent
/// decoder oracle) is compiled into `uzp-texture-tests.exe` alone.
const etcpak_sources = [_][]const u8{
    "ProcessDxtc.cpp",
    "bc7enc.cpp",
    "Dither.cpp",
};
/// Without contraction, so that bc7enc's float error terms are the same operations on every
/// target CPU (decision 315).
const etcpak_flags = cxx_flags ++ [_][]const u8{"-ffp-contract=off"};
/// tinyexr's implementation (`thirdparty/tinyexr/`, decision 089), one translation unit of
/// third-party code relative to `src/`: compiled without UzPainter's warning flags.
const tinyexr_unit = "export/tinyexr_unit.cpp";
/// spng is linked statically wherever the evaluator is (its bitmap decoder, `sources.h`).
const evaluator_flags = cxx_flags ++ own_warning_flags ++ [_][]const u8{ "-ffp-contract=off", "-DSPNG_STATIC" };
/// The procedural backend seam (`src/procedural/`, `05-procedural-content.md` §2, §3), relative to
/// `src/`; compiled with `evaluator_flags` (no contraction: its CPU reference mirrors the kernels).
const procedural_sources = [_][]const u8{
    "procedural/seam.cpp",
    "procedural/primitives.cpp",
    "procedural/hlsl_backend.cpp",
    "procedural/asset_library.cpp",
    "procedural/cli.cpp",
    "procedural/admission.cpp",
    "procedural/snapshot_backend.cpp",
    "procedural/snapshot_request.cpp",
    "procedural/filter_observation_source.cpp",
};
/// The filter families (`src/procedural/filters.h`, decision 328), relative to `src/`: compiled
/// into `uzp-proc-filter-tests.exe` with `procedural_sources`, with the evaluator's arithmetic
/// (the Levels filter is the native levels effect; filter effects blend through its effect mix),
/// and the generators' integer UNORM16 quotient that `filter/sharpen@2` fetches its codes with.
const procedural_filter_sources = [_][]const u8{
    "procedural/filters.cpp",
    "procedural/generators.cpp",
    "evaluator/arith.cpp",
    "evaluator/hwmath.cpp",
};
/// The mesh-map generator families (`src/procedural/generators.h`, decision 329), relative to
/// `src/`: compiled into `uzp-proc-generator-tests.exe` with `procedural_sources`.
const procedural_generator_sources = [_][]const u8{
    "procedural/generators.cpp",
};

/// The grunge and noise family (`src/procedural/grunges.h`, decision 331), relative to `src/`:
/// compiled into `uzp-proc-grunge-tests.exe` with `procedural_sources`.
const procedural_grunge_sources = [_][]const u8{"procedural/grunges.cpp"};

/// The folder `zig build release` writes, under `zig-out/`.
const release_dir = "release";
/// What the program is built from: the commit `--version` names is the last that changed one of them.
const program_paths = [_][]const u8{ "src", "python", "adapters", "assets", "thirdparty", "tools/capabilities", "build.zig", "native_input_key.zig" };
/// Ends of the names of the files under `thirdparty/` that carry a licence, a notice or an origin.
const licence_files = [_][]const u8{ "LICENSE", "LICENSE.txt", "LICENSE.md", "LICENSE-CODE.txt", "LICENSE-LLVM.txt", "LICENSE-MIT", "LICENSE-MIT.txt", "LICENSE-MS.txt", "NOTICES.txt", "AUTHORS.txt", "third-party-programs.txt", "third-party-programs-TBB.txt", "ORIGIN.md" };
/// Packages under `thirdparty/` that only the Linux build uses (decision 443).
const linux_packages = [_][]const u8{ "cpython-linux", "dxc-linux", "embree-linux", "freetype", "x11", "xorgproto" };

/// The material family (`src/procedural/materials.h`, decision 334), relative to `src/`: compiled
/// into `uzp-proc-material-tests.exe` with `procedural_sources`. `materials.cpp` embeds and includes
/// `procedural/shaders/proc_materials.hlsli`, the kernel text both lanes compile.
const procedural_material_sources = [_][]const u8{"procedural/materials.cpp"};
/// UzPainter's own procedural asset library (`src/procedural/asset_library.h`), installed beside
/// the executables as `bin/assets/procedural/`.
const procedural_assets_dir = "assets/procedural";
/// The project templates the evaluator reads (`src/evaluator/templates.h`), installed beside the
/// executables as `bin/assets/templates/`.
const templates_dir = "assets/templates";
/// The shipped export presets and their provenance records (`src/export/preset_aliases.h`),
/// installed beside the executables as `bin/assets/export-presets/`.
const export_presets_dir = "assets/export-presets";
/// The shipped CC0 display environments and their provenance records (`src/python/display.h`,
/// decision 132), installed beside the executables as `bin/assets/environments/`.
const environments_dir = "assets/environments";
/// The settings of the example eyes (`src/eyes/EYES.md`), installed beside the executables as `bin/assets/eyes/`.
const eyes_dir = "assets/eyes";
/// The tiles of fine detail and their library (`src/detail/DETAIL.md`), installed beside the executables as `bin/assets/detail/`.
const detail_dir = "assets/detail";
/// The marks of skin and their library (`src/python/PAINT.md`, section 9), installed beside the executables as `bin/assets/marks/`.
const marks_dir = "assets/marks";
/// The library of alphas (`src/python/PAINT.md`, section 10), installed beside the executables as `bin/assets/alphas/`.
const alphas_dir = "assets/alphas";
/// The mesh importers (`src/mesh/`, `docs/architecture/12-mesh-import.md`), relative to `src/`,
/// compiled with `uzp_core_flags` into `uzp_mesh.lib`.
const mesh_sources = [_][]const u8{
    "mesh/texturing_mesh.cpp",
    "mesh/mesh_builder.cpp",
    "mesh/obj_parser.cpp",
    "mesh/fbx_import.cpp",
    "mesh/gltf_import.cpp",
    "mesh/mesh_import.cpp",
    "mesh/mask_image.cpp",
    "mesh/tangents.cpp",
    "mesh/certificate.cpp",
    "mesh/reload.cpp",
    "mesh/fbx_write.cpp",
    "mesh/glb_write.cpp",
};
/// Third-party include directories of the mesh importers (`tools/vendoring/thirdparty.py`): ufbx,
/// fastgltf and the simdjson it parses with, and the PNG decoder of the orientation contract.
const mesh_thirdparty_include_dirs = [_][]const u8{
    "thirdparty/ufbx",
    "thirdparty/fastgltf/include",
    "thirdparty/simdjson/singleheader",
    "thirdparty/zlib",
    "thirdparty/spng/spng",
    "thirdparty/mikktspace",
};
/// ufbx's single C file, vendored unpatched.
const ufbx_flags = [_][]const u8{"-std=c11"};
/// fastgltf's units and the simdjson amalgamation it includes as `<simdjson.h>`, vendored
/// unpatched. Both select SIMD kernels at run time through function target attributes, which
/// Zig 0.15.2's clang no longer completes from the attribute alone: fastgltf's SSE4.2 CRC-32C
/// needs the `crc32` feature (`-mcrc32`) and simdjson's AVX-512 kernel the `evex512` feature
/// (`-mevex512`; both `ORIGIN.md` files). Zig passes the target's feature list after `-cflags`,
/// so the two features are added to the target of the library `uzp_gltf` instead. Neither
/// enables an instruction set by itself (`crc32` only backs the intrinsics, `evex512` only
/// widens AVX-512 code that a target region enables); the kernels still run only on processors
/// whose run-time check selects them.
const fastgltf_sources = [_][]const u8{ "fastgltf.cpp", "base64.cpp", "io.cpp" };

/// The project store (`src/store/`, `docs/architecture/09-project-file-format.md`), relative to
/// `src/`, compiled with `uzp_core_flags` into `uzp_store.lib` with SQLite and zstd.
const store_sources = [_][]const u8{
    "store/container.cpp",
    "store/blobs.cpp",
    "store/versioning.cpp",
    "store/integrity.cpp",
    "store/commit.cpp",
    "store/planes.cpp",
    "store/plane_integrity.cpp",
    "store/snapshots.cpp",
    "store/filter_observations.cpp",
    "store/observation_inventory.cpp",
    "store/project_store.cpp",
    "store/save.cpp",
    "store/compact.cpp",
    "store/lock.cpp",
    "store/inspect.cpp",
    "store/bundle_codec.cpp",
    "store/bundle.cpp",
    "store/census.cpp",
    "store/cli.cpp",
};
/// Test-only fault hooks of the store (`src/store/fault.h`): compiled, with
/// `-DUZP_STORE_FAULT_HOOKS=1` on every store source, into the store's test executables and a Debug
/// `UzPainter.exe` (decision 151), never into `uzp_store.lib`.
const store_fault_source = "store/fault.cpp";
const store_thirdparty_include_dirs = [_][]const u8{ "thirdparty/sqlite", "thirdparty/zstd/lib" };
/// The SQLite amalgamation with the options recorded in `thirdparty/sqlite/ORIGIN.md`.
const sqlite_flags = [_][]const u8{
    "-std=c11",
    "-DSQLITE_THREADSAFE=1",
    "-DSQLITE_DQS=0",
    "-DSQLITE_DEFAULT_FOREIGN_KEYS=1",
    "-DSQLITE_OMIT_LOAD_EXTENSION",
    "-DSQLITE_OMIT_DEPRECATED",
};
/// zstd without its x86-64 assembly (not vendored), multithreading or legacy formats.
const zstd_flags = [_][]const u8{ "-std=c11", "-DZSTD_DISABLE_ASM" };
const zstd_sources = [_][]const u8{
    "common/debug.c",
    "common/entropy_common.c",
    "common/error_private.c",
    "common/fse_decompress.c",
    "common/pool.c",
    "common/threading.c",
    "common/xxhash.c",
    "common/zstd_common.c",
    "compress/fse_compress.c",
    "compress/hist.c",
    "compress/huf_compress.c",
    "compress/zstd_compress.c",
    "compress/zstd_compress_literals.c",
    "compress/zstd_compress_sequences.c",
    "compress/zstd_compress_superblock.c",
    "compress/zstd_double_fast.c",
    "compress/zstd_fast.c",
    "compress/zstd_lazy.c",
    "compress/zstd_ldm.c",
    "compress/zstd_opt.c",
    "compress/zstd_preSplit.c",
    "compress/zstdmt_compress.c",
    "decompress/huf_decompress.c",
    "decompress/zstd_ddict.c",
    "decompress/zstd_decompress.c",
    "decompress/zstd_decompress_block.c",
};

/// Run-time files installed beside the executables (`zig-out/bin/`) as in the distribution
/// (`13-engine-integration.md` §5): repository path, then the path below `bin/`.
const dx_runtime_files = [_][2][]const u8{
    .{ "thirdparty/dxc/bin/x64/dxcompiler.dll", "dxcompiler.dll" },
    .{ "thirdparty/agility/build/native/bin/x64/D3D12Core.dll", "D3D12/D3D12Core.dll" },
};
/// Embree, and the Visual C++ runtime its prebuilt DLLs import, app-local
/// (`tools/vendoring/vcruntime.py`). `vcruntime140.dll` and `vcruntime140_1.dll` come with the
/// CPython embeddable package (`thirdparty/cpython/`, file version 14.51), which is newer than
/// `thirdparty/vc-runtime/`'s (14.44) and so serves Embree, `msvcp140.dll` and CPython alike.
const embree_runtime_files = [_][2][]const u8{
    .{ "thirdparty/embree/bin/embree4.dll", "embree4.dll" },
    .{ "thirdparty/embree/bin/tbb12.dll", "tbb12.dll" },
    .{ "thirdparty/vc-runtime/msvcp140.dll", "msvcp140.dll" },
};
/// The same libraries on Linux (decision 443), from the Linux package of the same releases.
const linux_dxc_runtime_files = [_][2][]const u8{
    .{ "thirdparty/dxc-linux/lib/libdxcompiler.so", "libdxcompiler.so" },
};
const linux_embree_runtime_files = [_][2][]const u8{
    .{ "thirdparty/embree-linux/lib64/libembree4.so.4", "libembree4.so.4" },
    .{ "thirdparty/embree-linux/lib64/libtbb.so.12", "libtbb.so.12" },
};
/// The CPython embeddable package (`thirdparty/cpython/`): every vendored file is installed
/// beside the executable except the licence text and the vendoring metadata.
const cpython_package_dir = "thirdparty/cpython";
const cpython_package_excluded = [_][]const u8{ ".txt", ".md", ".json" };
/// On Linux (decision 443) the interpreter's library, the one module of the standard library that
/// is the platform's, and the embeddable package's `python313.zip`, which is the same everywhere.
const linux_cpython_files = [_][2][]const u8{
    .{ linux_cpython_library, "libpython3.13.so.1.0" },
    .{ "thirdparty/cpython-linux/lib/python3.13/_sysconfigdata__linux_x86_64-linux-gnu.py", "_sysconfigdata__linux_x86_64-linux-gnu.py" },
    .{ "thirdparty/cpython/python313.zip", "python313.zip" },
};
/// UzPainter's module search path of the embedded interpreter, beside `python313.dll`.
const cpython_pth_file = "src/python/python313._pth";
/// The pure-Python packages of the embedded interpreter (`python/`, `python/FACADE.md`): the
/// `uzpainter` compatibility facade, `uzpainter_plugins` and their implementation
/// `uzpainter_facade` (phase1.20_pyapi-facade), installed into `bin/python/`, a folder of the
/// module search path (`python313._pth`). Only the `.py` sources are installed.
const facade_dir = "python";
const facade_included = [_][]const u8{".py"};
/// The pinned wheel closure of the MCP SDK (`tools/vendoring/wheels.py`), unpacked into
/// `bin/Lib/site-packages/`.
const wheels_dir = "thirdparty/python-wheels";
/// Top-level wheel folders left out of the install, with the reasons in
/// `tools/vendoring/wheels.py` (`NOT_INSTALLED`): pywin32's Pythonwin (needs the MFC runtime,
/// which is not shipped) and `adodbapi` (LGPL-2.1); the MCP SDK uses neither.
const wheel_folders_not_installed = [_][]const u8{ "pythonwin", "adodbapi" };

/// Windows system libraries the core links against (import libraries from Zig's MinGW-w64).
const system_libraries = [_][]const u8{
    "d3d12",
    "dxgi",
    "dxguid",
    "dbghelp",
    "winmm",
    "xinput1_4",
    "shcore",
    "ole32",
    "shell32",
    "user32",
    "gdi32",
};

pub fn build(b: *std.Build) void {
    const windows_target: std.Target.Query = .{ .cpu_arch = .x86_64, .os_tag = .windows, .abi = .gnu };
    const linux_target: std.Target.Query = .{ .cpu_arch = .x86_64, .os_tag = .linux, .abi = .gnu };
    const target = b.standardTargetOptions(.{
        .default_target = if (builtin.os.tag == .linux) linux_target else windows_target,
        .whitelist = &.{ windows_target, linux_target },
    });
    const windows = target.result.os.tag == .windows;
    const agility_sources: []const []const u8 = if (windows) &.{agility_export_source} else &.{};
    const dxc_runtime_files: []const [2][]const u8 = if (windows) &dx_runtime_files else &linux_dxc_runtime_files;
    const embree_files: []const [2][]const u8 = if (windows) &embree_runtime_files else &linux_embree_runtime_files;
    const vcruntime_files: []const []const u8 = if (windows) &.{ "vcruntime140.dll", "vcruntime140_1.dll" } else &.{};
    const optimize = b.standardOptimizeOption(.{});
    // Sources that `#embed` a file carry its bytes in their cache key (`EmbedInputs`).
    var embed_inputs: EmbedInputs = .{ .b = b };
    const native_input_inventory = b.option([]const u8, "native-input-inventory", "Write each native artifact's input key, roots and inputs to this build-root relative file (decision 394)");
    // When `build()` returns, in this order: the `#embed` guard, then the native input key
    // (`native_input_key.zig`, decision 394), which stamps every executable and library with a
    // digest of the files under its source and include roots and their `#embed` targets. It runs
    // last because it needs the final module graphs and link objects.
    defer {
        embed_inputs.check();
        const embed_targets = embed_inputs.targets();
        native_input_key.stampAll(b, .{
            .widen = &.{ "src", "tests", "thirdparty/*" },
            .extra_inputs = &embed_targets,
            .inventory = native_input_inventory,
        });
    }

    // ── uzrendercore: the vendored render core as a static library ──────────────────────────

    const core_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, core_mod);
    core_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = coreSources(b, windows),
        .flags = &cxx_flags,
    });
    if (windows) core_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = &.{"engine/rhi/dx12/dx12_d3d12ma.cpp"},
        .flags = &d3d12ma_flags,
    }) else core_mod.addCSourceFiles(.{
        .root = b.path("src/platform/linux"),
        .files = &linux_platform_sources,
        .flags = &cxx_flags,
    });
    core_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/spdlog/src"),
        .files = &spdlog_sources,
        .flags = &cxx_flags,
    });
    // volk's implementation is compiled by `engine/rhi/vulkan/vulkan_device.cpp`, which
    // defines VOLK_IMPLEMENTATION before including volk.h (volk.h then includes volk.c), so
    // volk.c is not compiled on its own.
    core_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/spirv-reflect"),
        .files = &.{"spirv_reflect.c"},
        .flags = &.{"-std=c11"},
    });
    for (system_libraries) |name| linkWindowsLibrary(core_mod, name);

    const core_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzrendercore",
        .root_module = core_mod,
    });
    const install_core = b.addInstallArtifact(core_lib, .{});
    b.getInstallStep().dependOn(&install_core.step);

    const core_step = b.step("render-core", "Build the vendored render core as a static library");
    core_step.dependOn(&install_core.step);

    // ── Native tests of the local modifications (MODIFICATIONS.md) ───────────────────────────

    const test_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, test_mod);
    test_mod.addCSourceFiles(.{
        .root = b.path("tests/native"),
        .files = &.{"vendor_modifications_test.cpp"},
        .flags = &cxx_flags,
    });
    test_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    test_mod.linkLibrary(core_lib);
    for (system_libraries) |name| linkWindowsLibrary(test_mod, name);
    // Module enumeration and file version resources for the Agility SDK check.
    linkWindowsLibrary(test_mod, "psapi");
    linkWindowsLibrary(test_mod, "version");

    const test_exe = b.addExecutable(.{
        .name = "uzp-vendor-tests",
        .root_module = test_mod,
    });

    // Run-time files beside the executables, laid out as in the distribution (`13-…` §5).
    const dx_runtime = b.allocator.alloc(*std.Build.Step, dxc_runtime_files.len) catch @panic("OOM");
    for (dxc_runtime_files, 0..) |file, i| {
        dx_runtime[i] = &b.addInstallBinFile(b.path(file[0]), file[1]).step;
    }

    const tests_step = b.step("native-tests", "Build the native tests of the vendored modifications");
    tests_step.dependOn(&b.addInstallArtifact(test_exe, .{}).step);
    for (dx_runtime) |step| tests_step.dependOn(step);
    b.getInstallStep().dependOn(tests_step);

    // ── UzPainter.exe ────────────────────────────────────────────────────────────────────────

    // The Zig release and build mode are recorded in the `selftest` report.
    const app_defines = [_][]const u8{
        b.fmt("-DUZP_ZIG_VERSION=\"{s}\"", .{builtin.zig_version_string}),
        b.fmt("-DUZP_BUILD_MODE=\"{s}\"", .{@tagName(optimize)}),
    };
    const app_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, app_mod);
    app_mod.addIncludePath(b.path("src"));
    addAppIncludePaths(b, app_mod);
    app_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &app_sources,
        .flags = &(cxx_flags ++ [_][]const u8{"-DSPNG_STATIC"} ++ app_defines),
    });
    const render_hook_flags: []const []const u8 = if (optimize == .Debug) &.{"-DUZP_WORKER_FAULT_HOOKS=1"} else &.{};
    const render_fault_flags = std.mem.concat(b.allocator, []const u8, &.{ &(cxx_flags ++ own_warning_flags), render_hook_flags }) catch @panic("OOM");
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &uv_sources, .flags = &uv_flags });
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &(surface_sources ++ review_sources ++ eyes_sources ++ detail_sources), .flags = &uv_flags });
    embed_inputs.add(app_mod, "src", &render_sources, render_fault_flags);
    app_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    // `--version` alone names the commit, so a new commit compiles this file and no other.
    const source_version = sourceVersion(b);
    app_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"main.cpp"},
        .flags = &(cxx_flags ++ [_][]const u8{
            b.fmt("-DUZP_COMMIT=\"{s}\"", .{source_version.commit}),
            b.fmt("-DUZP_UNCOMMITTED={s}", .{if (source_version.uncommitted) "true" else "false"}),
        } ++ app_defines),
    });
    // zlib and spng (the selftest's PNG encoder, the bitmap decoder) come from `uzp_mesh`, which
    // compiles them with the same flags and is linked below with the mesh importers.
    app_mod.linkLibrary(core_lib);
    for (system_libraries) |name| linkWindowsLibrary(app_mod, name);
    // Module enumeration, file version resources and the registry (OS build) for the report.
    linkWindowsLibrary(app_mod, "psapi");
    linkWindowsLibrary(app_mod, "version");
    linkWindowsLibrary(app_mod, "advapi32");
    // `UzPainter.exe` imports `python313.dll` (the embedded interpreter, `src/python/`).
    linkPython(b, app_mod);

    // The manifest's only setting: no console window when started without a console (decision 252).
    const app_exe = b.addExecutable(.{
        .name = "UzPainter",
        .root_module = app_mod,
        .win32_manifest = if (windows) b.path("src/UzPainter.manifest") else null,
    });
    if (windows) app_mod.addWin32ResourceFile(.{ .file = b.path("src/UzPainter.rc") });

    const painter_step = b.step("painter", "Build UzPainter.exe with its run-time files");
    painter_step.dependOn(&b.addInstallArtifact(app_exe, .{}).step);
    for (dx_runtime) |step| painter_step.dependOn(step);
    for (embree_files) |file| {
        painter_step.dependOn(&b.addInstallBinFile(b.path(file[0]), file[1]).step);
    }
    installPython(b, painter_step, windows);
    const facade_install = b.addInstallDirectory(.{
        .source_dir = b.path(facade_dir),
        .install_dir = .bin,
        .install_subdir = "python",
        .include_extensions = &facade_included,
    });
    painter_step.dependOn(&facade_install.step);
    const wheels_install = InstallWheels.create(b, b.path(wheels_dir), .bin, "Lib/site-packages", windows);
    painter_step.dependOn(&wheels_install.step);

    // ── Capability manifest (docs/architecture/10-python-api.md §3) ───────────────────────────

    // The generator reads the Tier 0 manifests and the architecture headings it cites, which a
    // directory argument does not hash, so it runs on every build (it takes well under a second).
    const python = b.option([]const u8, "python", "Python 3.13 that runs the capability manifest generator and compiles the installed bytecode (default: python on PATH)") orelse "python";
    const capabilities_run = b.addSystemCommand(&.{ python, "-I" });
    capabilities_run.setName("generate capabilities.json");
    capabilities_run.addFileArg(b.path("tools/capabilities/generate_capabilities.py"));
    capabilities_run.addArg("--inventory");
    capabilities_run.addFileArg(b.path("tools/capabilities/painter-api-inventory.json"));
    capabilities_run.addArg("--additions");
    capabilities_run.addFileArg(b.path("tools/capabilities/uzpainter-additions.json"));
    capabilities_run.addArg("--compositor");
    capabilities_run.addFileArg(b.path("tools/capabilities/compositor-capabilities.json"));
    // The requirement-to-typed-operation matrix (11-mcp-server.md §2, decision 182): the build
    // fails on a missing row, an unregistered tool or an available row without its fixture.
    capabilities_run.addArg("--tools");
    capabilities_run.addFileArg(b.path("tools/capabilities/mcp-tools.json"));
    capabilities_run.addArg("--matrix");
    capabilities_run.addFileArg(b.path("tools/capabilities/operation-matrix.json"));
    capabilities_run.addArg("--repo-root");
    capabilities_run.addDirectoryArg(b.path("."));
    capabilities_run.addArg("--output");
    const capabilities_json = capabilities_run.addOutputFileArg("capabilities.json");
    capabilities_run.has_side_effects = true;
    const capabilities_step = b.step("capabilities", "Generate the capability manifest bin/capabilities.json");
    capabilities_step.dependOn(&b.addInstallBinFile(capabilities_json, "capabilities.json").step);
    painter_step.dependOn(capabilities_step);

    // ── Bytecode of the installed Python (decision 253) ───────────────────────────────────────

    // Checked-hash `.pyc` files beside the installed facade and wheels, so no process compiles
    // them again (the MCP SDK took 0.8 s to compile on every supervisor start). The interpreter
    // checks each against its source's hash on import and compiles a changed source in memory, as
    // it does without bytecode (`write_bytecode` stays 0: nothing is written at run time). They
    // are named for the build's Python (`<module>.cpython-313.pyc` for 3.13, the embedded
    // interpreter's tag); another version's files are never read by it. The wheels' folder is
    // unpacked anew by every build, so this runs on every build too (about a second).
    const bytecode = addBytecode(b, python, .bin);
    bytecode.step.dependOn(&facade_install.step);
    bytecode.step.dependOn(&wheels_install.step);
    painter_step.dependOn(&bytecode.step);
    b.getInstallStep().dependOn(painter_step);

    // ── Native tests of the probe decisions (src/selftest/probe_report.h) ─────────────────────

    const probe_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, probe_tests_mod);
    probe_tests_mod.addIncludePath(b.path("src"));
    probe_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/native"),
        .files = &.{"selftest_probes_test.cpp"},
        .flags = &cxx_flags,
    });
    probe_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"selftest/probe_report.cpp"},
        .flags = &cxx_flags,
    });
    probe_tests_mod.linkLibrary(core_lib);
    for (system_libraries) |name| linkWindowsLibrary(probe_tests_mod, name);

    const probe_tests_exe = b.addExecutable(.{
        .name = "uzp-probe-tests",
        .root_module = probe_tests_mod,
    });
    const probe_tests_step = b.step("probe-tests", "Build the native tests of the selftest probe decisions");
    probe_tests_step.dependOn(&b.addInstallArtifact(probe_tests_exe, .{}).step);
    b.getInstallStep().dependOn(probe_tests_step);

    // ── Native tests of the render layer (src/render/, tests/render/) ─────────────────────────

    const render_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, render_tests_mod);
    render_tests_mod.addIncludePath(b.path("src"));
    render_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/render"),
        .files = &.{
            "render_core_test.cpp",
            "uv_raster_test.cpp",
            "image_passes_test.cpp",
            "vulkan_test.cpp",
            "ray_query_test.cpp",
            "reference/image_reference.cpp",
        },
        .flags = render_fault_flags,
    });
    embed_inputs.add(render_tests_mod, "src", &render_sources, render_fault_flags);
    render_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    render_tests_mod.linkLibrary(core_lib);
    for (system_libraries) |name| linkWindowsLibrary(render_tests_mod, name);
    // File version resources (the DXC identity in the kernel cache key).
    linkWindowsLibrary(render_tests_mod, "version");

    const render_tests_exe = b.addExecutable(.{
        .name = "uzp-render-tests",
        .root_module = render_tests_mod,
    });
    const render_tests_step = b.step("render-tests", "Build the native tests of the render layer");
    render_tests_step.dependOn(&b.addInstallArtifact(render_tests_exe, .{}).step);
    for (dx_runtime) |step| render_tests_step.dependOn(step);
    b.getInstallStep().dependOn(render_tests_step);

    // ── Tangent-frame prototype of the normal-convention fixture (phase0.9) ───────────────────

    const prototype_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    for (prototype_include_dirs) |dir| prototype_mod.addIncludePath(b.path(dir));
    prototype_mod.addCSourceFiles(.{
        .root = b.path("src/prototype"),
        .files = &.{"normal_prototype.cpp"},
        .flags = &(cxx_flags ++ [_][]const u8{"-DSPNG_STATIC"}),
    });
    prototype_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/mikktspace"),
        .files = &.{"mikktspace.c"},
        .flags = &mikktspace_flags,
    });
    prototype_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/zlib"),
        .files = &zlib_sources,
        .flags = &.{"-std=c11"},
    });
    prototype_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/spng/spng"),
        .files = &.{"spng.c"},
        .flags = &spng_flags,
    });
    const prototype_exe = b.addExecutable(.{
        .name = "uzp-normal-prototype",
        .root_module = prototype_mod,
    });
    const prototype_step = b.step("normal-prototype", "Build the tangent-frame prototype of the normal-convention fixture");
    prototype_step.dependOn(&b.addInstallArtifact(prototype_exe, .{}).step);
    b.getInstallStep().dependOn(prototype_step);

    // ── The document model as a static library (phase1.3_document-model) ─────────────────────
    // Only `src/` and the C++ runtime: no render layer, render core, system library or GPU, so
    // it builds and its tests run on the CPU lane.

    const uzp_core_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    uzp_core_mod.addIncludePath(b.path("src"));
    uzp_core_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &uzp_core_sources,
        .flags = &uzp_core_flags,
    });
    const uzp_core_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzp_core",
        .root_module = uzp_core_mod,
    });
    const install_uzp_core = b.addInstallArtifact(uzp_core_lib, .{});
    b.getInstallStep().dependOn(&install_uzp_core.step);
    const uzp_core_step = b.step("uzp-core", "Build the document model as a static library");
    uzp_core_step.dependOn(&install_uzp_core.step);

    // ── Native tests of the document model (phase1.1_docmodel-types-manifest) ─────────────────

    const uzp_core_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    uzp_core_tests_mod.addIncludePath(b.path("src"));
    uzp_core_tests_mod.linkLibrary(uzp_core_lib);
    uzp_core_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/uzp_core"),
        .files = &.{"uzp_core_test.cpp"},
        .flags = &uzp_core_flags,
    });
    const uzp_core_tests_exe = b.addExecutable(.{
        .name = "uzp-core-tests",
        .root_module = uzp_core_tests_mod,
    });
    const uzp_core_tests_step = b.step("uzp-core-tests", "Build the native tests of the document model");
    uzp_core_tests_step.dependOn(&b.addInstallArtifact(uzp_core_tests_exe, .{}).step);
    b.getInstallStep().dependOn(uzp_core_tests_step);

    // ── Native tests of transactions and name addressing (phase1.2_docmodel-transactions) ─────

    const uzp_core_txn_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    uzp_core_txn_tests_mod.addIncludePath(b.path("src"));
    uzp_core_txn_tests_mod.linkLibrary(uzp_core_lib);
    uzp_core_txn_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/uzp_core"),
        .files = &.{"transaction_test.cpp"},
        .flags = &uzp_core_flags,
    });
    const uzp_core_txn_tests_exe = b.addExecutable(.{
        .name = "uzp-core-transaction-tests",
        .root_module = uzp_core_txn_tests_mod,
    });
    const uzp_core_txn_tests_step = b.step("uzp-core-transaction-tests", "Build the native tests of transactions and name addressing");
    uzp_core_txn_tests_step.dependOn(&b.addInstallArtifact(uzp_core_txn_tests_exe, .{}).step);
    b.getInstallStep().dependOn(uzp_core_txn_tests_step);

    // ── CPU baker feasibility (phase3.1_baker-request-model slice, decision 302) ─────────────
    // `src/bake/` on Embree's C API, which `embree4.dll` beside the executable provides at run
    // time (headers only at build time); CPU only, so the tests run on the CPU lane.

    const bake_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    bake_tests_mod.addIncludePath(b.path("src"));
    bake_tests_mod.addIncludePath(b.path("thirdparty/embree/include"));
    bake_tests_mod.linkLibrary(uzp_core_lib);
    bake_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "bake/bake_request.cpp", "bake/baker.cpp", "bake/baking_parameters.cpp", "bake/embree_api.cpp", "bake/embree_baker.cpp", "bake/ray_reach.cpp", "bake/nearest_texel.cpp", "bake/mesh_inputs.cpp", "bake/sampling.cpp", "bake/id_baker.cpp", "bake/position_baker.cpp", "bake/world_normal_baker.cpp", "bake/opacity_baker.cpp", "bake/height_baker.cpp", "bake/thickness_baker.cpp", "bake/dilation.cpp", "bake/production_maps.cpp" },
        .flags = &bake_flags,
    });
    bake_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/bake"),
        .files = &.{"bake_feasibility_test.cpp"},
        .flags = &bake_flags,
    });
    embed_inputs.add(bake_tests_mod, "src", &bake_catalog_sources, &bake_flags);
    const bake_tests_exe = b.addExecutable(.{
        .name = "uzp-bake-feasibility-tests",
        .root_module = bake_tests_mod,
    });
    const bake_tests_step = b.step("bake-feasibility-tests", "Build the native tests of the CPU baker feasibility slice with Embree beside them");
    bake_tests_step.dependOn(&b.addInstallArtifact(bake_tests_exe, .{}).step);
    for (embree_files) |file| {
        bake_tests_step.dependOn(&b.addInstallBinFile(b.path(file[0]), file[1]).step);
    }
    for (vcruntime_files) |name| {
        bake_tests_step.dependOn(&b.addInstallBinFile(b.path(b.fmt("{s}/{s}", .{ cpython_package_dir, name })), name).step);
    }
    b.getInstallStep().dependOn(bake_tests_step);

    // ── Mesh importers (phase1.4_mesh-importers) ─────────────────────────────────────────────
    // UzPainter's own OBJ parser and its FBX (ufbx) and glTF (fastgltf on simdjson) loaders, over
    // the document model; CPU only, so the tests run on the CPU lane. `src/mesh/` compiles
    // with `-Wall -Wextra -Werror` including the ufbx and fastgltf headers it uses; the vendored
    // sources keep their own flags.

    const mesh_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    mesh_mod.addIncludePath(b.path("src"));
    for (mesh_thirdparty_include_dirs) |dir| mesh_mod.addIncludePath(b.path(dir));
    mesh_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &mesh_sources,
        .flags = &(uzp_core_flags ++ [_][]const u8{"-DSPNG_STATIC"}),
    });
    mesh_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/mikktspace"),
        .files = &.{"mikktspace.c"},
        .flags = &mikktspace_flags,
    });
    mesh_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/ufbx"),
        .files = &.{"ufbx.c"},
        .flags = &ufbx_flags,
    });
    var gltf_query = target.query;
    gltf_query.cpu_features_add.addFeature(@intFromEnum(std.Target.x86.Feature.crc32));
    gltf_query.cpu_features_add.addFeature(@intFromEnum(std.Target.x86.Feature.evex512));
    const gltf_mod = b.createModule(.{
        .target = b.resolveTargetQuery(gltf_query),
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    gltf_mod.addIncludePath(b.path("thirdparty/fastgltf/include"));
    gltf_mod.addIncludePath(b.path("thirdparty/simdjson/singleheader"));
    gltf_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/simdjson/singleheader"),
        .files = &.{"simdjson.cpp"},
        .flags = &cxx_flags,
    });
    gltf_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/fastgltf/src"),
        .files = &fastgltf_sources,
        .flags = &cxx_flags,
    });
    const gltf_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzp_gltf",
        .root_module = gltf_mod,
    });
    mesh_mod.linkLibrary(gltf_lib);
    mesh_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/zlib"),
        .files = &zlib_sources,
        .flags = &.{"-std=c11"},
    });
    mesh_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/spng/spng"),
        .files = &.{"spng.c"},
        .flags = &spng_flags,
    });
    mesh_mod.linkLibrary(uzp_core_lib);
    const mesh_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzp_mesh",
        .root_module = mesh_mod,
    });
    const gltf_consumer_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    gltf_consumer_mod.addIncludePath(b.path("src"));
    gltf_consumer_mod.addIncludePath(b.path("thirdparty/fastgltf/include"));
    gltf_consumer_mod.addIncludePath(b.path("thirdparty/spng/spng"));
    gltf_consumer_mod.linkLibrary(mesh_lib);
    gltf_consumer_mod.linkLibrary(gltf_lib);
    gltf_consumer_mod.linkLibrary(uzp_core_lib);
    gltf_consumer_mod.addCSourceFiles(.{
        .root = b.path("tests/export"),
        .files = &.{"gltf_consumer.cpp"},
        .flags = &(uzp_core_flags ++ [_][]const u8{"-DSPNG_STATIC"}),
    });
    const gltf_consumer_exe = b.addExecutable(.{
        .name = "uzp-gltf-consumer",
        .root_module = gltf_consumer_mod,
    });
    const gltf_consumer_step = b.step("gltf-consumer", "Build the CPU glTF consumer fixture");
    gltf_consumer_step.dependOn(&b.addInstallArtifact(gltf_consumer_exe, .{}).step);
    const material_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    material_tests_mod.addIncludePath(b.path("src"));
    material_tests_mod.linkLibrary(uzp_core_lib);
    material_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{"export/uzmat_writer.cpp"},
        .flags = &uzp_core_flags,
    });
    material_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/export"),
        .files = &.{"uzmat_test.cpp"},
        .flags = &uzp_core_flags,
    });
    const material_tests_exe = b.addExecutable(.{
        .name = "uzp-material-tests",
        .root_module = material_tests_mod,
    });
    const material_tests_step = b.step("uzp-material-tests", "Build the CPU tests of the .uzmat material writer");
    material_tests_step.dependOn(&b.addInstallArtifact(material_tests_exe, .{}).step);
    // The CPU baker reads high and cage mesh files with the mesh loaders (decision 311).
    bake_tests_mod.linkLibrary(mesh_lib);
    // Evidence maps, used-surface accounting, `BakeReceipt` and atomic publication
    // (phase3.3_baker-evidence-publication, decision 347). Map files use the export's PNG encoder
    // over the zlib `uzp_mesh` compiles.
    bake_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "bake/bake_accounting.cpp", "bake/bake_receipt.cpp", "bake/bake_publication.cpp", "bake/job.cpp", "bake/job_inputs.cpp", "bake/baking_project.cpp", "export/png_writer.cpp" },
        .flags = &bake_flags,
    });
    bake_tests_mod.addIncludePath(b.path("thirdparty/zlib"));

    const mesh_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    mesh_tests_mod.addIncludePath(b.path("src"));
    mesh_tests_mod.linkLibrary(mesh_lib);
    mesh_tests_mod.linkLibrary(uzp_core_lib);
    mesh_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/mesh"),
        .files = &.{"mesh_test.cpp"},
        .flags = &uzp_core_flags,
    });
    const mesh_tests_exe = b.addExecutable(.{
        .name = "uzp-mesh-tests",
        .root_module = mesh_tests_mod,
    });
    const mesh_tests_step = b.step("mesh-tests", "Build the mesh importers and their native tests");
    mesh_tests_step.dependOn(&b.addInstallArtifact(mesh_tests_exe, .{}).step);

    // The `uv` verb alone (`src/uv/UV.md`, decision 436): `uzp-uv-tests.exe` runs it for
    // `tests/uv/test_uv_cli.py`, with Embree beside it. CPU only.
    const uv_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    uv_tests_mod.addIncludePath(b.path("src"));
    uv_tests_mod.addIncludePath(b.path("thirdparty/embree/include"));
    uv_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    uv_tests_mod.linkLibrary(mesh_lib);
    uv_tests_mod.linkLibrary(uzp_core_lib);
    uv_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &uv_sources, .flags = &uv_flags });
    uv_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "bake/embree_api.cpp", "export/png_writer.cpp" },
        .flags = &uzp_core_flags,
    });
    uv_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/uv"),
        .files = &.{"uv_cli.cpp"},
        .flags = &uzp_core_flags,
    });
    const uv_tests_exe = b.addExecutable(.{
        .name = "uzp-uv-tests",
        .root_module = uv_tests_mod,
    });
    const uv_tests_step = b.step("uv-tests", "Build the `uv` verb alone, for its tests, with Embree beside it");
    uv_tests_step.dependOn(&b.addInstallArtifact(uv_tests_exe, .{}).step);
    for (embree_files) |file| {
        uv_tests_step.dependOn(&b.addInstallBinFile(b.path(file[0]), file[1]).step);
    }
    for (vcruntime_files) |name| {
        uv_tests_step.dependOn(&b.addInstallBinFile(b.path(b.fmt("{s}/{s}", .{ cpython_package_dir, name })), name).step);
    }
    b.getInstallStep().dependOn(uv_tests_step);

    // The `masks` verb alone (`src/surface/SURFACE.md`): `uzp-surface-tests.exe` runs it for
    // `tests/surface/`. CPU only.
    const surface_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    surface_tests_mod.addIncludePath(b.path("src"));
    surface_tests_mod.addIncludePath(b.path("thirdparty/embree/include"));
    surface_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    surface_tests_mod.linkLibrary(mesh_lib);
    surface_tests_mod.linkLibrary(uzp_core_lib);
    surface_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &uv_sources, .flags = &uv_flags });
    surface_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &surface_sources, .flags = &uv_flags });
    surface_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "bake/embree_api.cpp", "export/png_writer.cpp" },
        .flags = &uzp_core_flags,
    });
    surface_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/surface"),
        .files = &.{"surface_cli.cpp"},
        .flags = &uzp_core_flags,
    });
    const surface_tests_exe = b.addExecutable(.{
        .name = "uzp-surface-tests",
        .root_module = surface_tests_mod,
    });
    const surface_tests_step = b.step("surface-tests", "Build the `masks` verb alone, for its tests");
    surface_tests_step.dependOn(&b.addInstallArtifact(surface_tests_exe, .{}).step);
    b.getInstallStep().dependOn(surface_tests_step);

    // The `eye` verb alone (`src/eyes/EYES.md`): `uzp-eyes-tests.exe` runs it for `tests/eyes/`. CPU only.
    const eyes_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    eyes_tests_mod.addIncludePath(b.path("src"));
    eyes_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    eyes_tests_mod.linkLibrary(mesh_lib);
    eyes_tests_mod.linkLibrary(uzp_core_lib);
    eyes_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &([_][]const u8{ "uv/piece.cpp", "uv/files.cpp" } ++ eyes_sources), .flags = &uv_flags });
    eyes_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{"export/png_writer.cpp"}, .flags = &uzp_core_flags });
    eyes_tests_mod.addCSourceFiles(.{ .root = b.path("tests/eyes"), .files = &.{"eyes_cli.cpp"}, .flags = &uzp_core_flags });
    const eyes_tests_exe = b.addExecutable(.{ .name = "uzp-eyes-tests", .root_module = eyes_tests_mod });
    const eyes_tests_step = b.step("eyes-tests", "Build the `eye` verb alone, for its tests");
    eyes_tests_step.dependOn(&b.addInstallArtifact(eyes_tests_exe, .{}).step);
    b.getInstallStep().dependOn(eyes_tests_step);

    // The `detail` verb alone (`src/detail/DETAIL.md`): `uzp-detail-tests.exe` runs it for `tests/detail/`. CPU only.
    const detail_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    detail_tests_mod.addIncludePath(b.path("src"));
    detail_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    detail_tests_mod.linkLibrary(mesh_lib);
    detail_tests_mod.linkLibrary(uzp_core_lib);
    detail_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &([_][]const u8{ "uv/piece.cpp", "uv/files.cpp", "surface/surface.cpp", "surface/sampling.cpp" } ++ detail_sources), .flags = &uv_flags });
    detail_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{"export/png_writer.cpp"}, .flags = &uzp_core_flags });
    detail_tests_mod.addCSourceFiles(.{ .root = b.path("tests/detail"), .files = &.{"detail_cli.cpp"}, .flags = &uzp_core_flags });
    const detail_tests_exe = b.addExecutable(.{ .name = "uzp-detail-tests", .root_module = detail_tests_mod });
    const detail_tests_step = b.step("detail-tests", "Build the `detail` verb alone, for its tests");
    detail_tests_step.dependOn(&b.addInstallArtifact(detail_tests_exe, .{}).step);
    b.getInstallStep().dependOn(detail_tests_step);

    // The mesh reload (phase1.6_mesh-reload): `uzp-mesh-reload-tests.exe`
    // (`tests/mesh/reload_test.cpp`), CPU only.
    const mesh_reload_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    mesh_reload_tests_mod.addIncludePath(b.path("src"));
    mesh_reload_tests_mod.linkLibrary(mesh_lib);
    mesh_reload_tests_mod.linkLibrary(uzp_core_lib);
    mesh_reload_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/mesh"),
        .files = &.{"reload_test.cpp"},
        .flags = &uzp_core_flags,
    });
    const mesh_reload_tests_exe = b.addExecutable(.{
        .name = "uzp-mesh-reload-tests",
        .root_module = mesh_reload_tests_mod,
    });
    mesh_tests_step.dependOn(&b.addInstallArtifact(mesh_reload_tests_exe, .{}).step);

    // The normal-convention fixture re-run with the production tangent frames
    // (phase1.5_mesh-tangents-certificate): the Phase 0 prototype's bake over `src/mesh/`.
    const normal_bake_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    normal_bake_mod.addIncludePath(b.path("src"));
    normal_bake_mod.addIncludePath(b.path("thirdparty/spng/spng"));
    normal_bake_mod.linkLibrary(mesh_lib);
    normal_bake_mod.linkLibrary(uzp_core_lib);
    normal_bake_mod.addCSourceFiles(.{
        .root = b.path("tests/mesh"),
        .files = &.{"normal_bake.cpp"},
        .flags = &(uzp_core_flags ++ [_][]const u8{"-DSPNG_STATIC"}),
    });
    const normal_bake_exe = b.addExecutable(.{
        .name = "uzp-normal-bake",
        .root_module = normal_bake_mod,
    });
    mesh_tests_step.dependOn(&b.addInstallArtifact(normal_bake_exe, .{}).step);
    b.getInstallStep().dependOn(mesh_tests_step);

    // ── Project store (phase1.4_store-container-operations) ──────────────────────────────────
    // The `.uzp` container over the document model: SQLite and zstd compiled in, CPU only, so the
    // tests run on the CPU lane. `sqlite3.h` and `zstd.h` compile warning-free under the
    // store's `-Wall -Wextra -Werror`. The test executable compiles the store sources again with
    // the fault hooks; the library never contains them.

    const store_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addStoreSources(b, store_mod, &uzp_core_flags);
    store_mod.linkLibrary(uzp_core_lib);
    const store_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzp_store",
        .root_module = store_mod,
    });

    // Baking settings/group persistence: document transactions and a real save/reopen, no GPU.
    const baking_project_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    baking_project_tests_mod.addIncludePath(b.path("src"));
    baking_project_tests_mod.linkLibrary(store_lib);
    baking_project_tests_mod.linkLibrary(uzp_core_lib);
    baking_project_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "bake/bake_request.cpp", "bake/baking_parameters.cpp", "bake/baking_project.cpp" },
        .flags = &uzp_core_flags,
    });
    baking_project_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/bake"),
        .files = &.{"baking_project_test.cpp"},
        .flags = &uzp_core_flags,
    });
    embed_inputs.add(baking_project_tests_mod, "src", &bake_catalog_sources, &uzp_core_flags);
    const baking_project_tests_exe = b.addExecutable(.{
        .name = "uzp-baking-project-tests",
        .root_module = baking_project_tests_mod,
    });
    const baking_project_tests_step = b.step("baking-project-tests", "Build CPU baking settings persistence tests");
    baking_project_tests_step.dependOn(&b.addInstallArtifact(baking_project_tests_exe, .{}).step);
    b.getInstallStep().dependOn(baking_project_tests_step);
    const install_store = b.addInstallArtifact(store_lib, .{});
    const store_step = b.step("uzp-store", "Build the project store as a static library");
    store_step.dependOn(&install_store.step);
    b.getInstallStep().dependOn(&install_store.step);

    const store_hook_flags = uzp_core_flags ++ [_][]const u8{"-DUZP_STORE_FAULT_HOOKS=1"};
    const store_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addStoreSources(b, store_tests_mod, &store_hook_flags);
    store_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{store_fault_source},
        .flags = &store_hook_flags,
    });
    store_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/store"),
        .files = &.{"store_test.cpp"},
        .flags = &store_hook_flags,
    });
    store_tests_mod.linkLibrary(uzp_core_lib);
    const store_tests_exe = b.addExecutable(.{
        .name = "uzp-store-tests",
        .root_module = store_tests_mod,
    });
    const store_tests_step = b.step("uzp-store-tests", "Build the native tests of the project store (with its fault hooks)");
    store_tests_step.dependOn(&b.addInstallArtifact(store_tests_exe, .{}).step);
    b.getInstallStep().dependOn(store_tests_step);

    // Saving, retention, compaction, revert and the lock sidecar (phase1.6_store-save-retention):
    // their own test executable, with the same hooked store sources.
    const store_save_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addStoreSources(b, store_save_tests_mod, &store_hook_flags);
    store_save_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{store_fault_source},
        .flags = &store_hook_flags,
    });
    store_save_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/store"),
        .files = &.{"save_test.cpp"},
        .flags = &store_hook_flags,
    });
    store_save_tests_mod.linkLibrary(uzp_core_lib);
    const store_save_tests_exe = b.addExecutable(.{
        .name = "uzp-store-save-tests",
        .root_module = store_save_tests_mod,
    });
    const store_save_tests_step = b.step("uzp-store-save-tests", "Build the native save, retention and lock tests of the project store");
    store_save_tests_step.dependOn(&b.addInstallArtifact(store_save_tests_exe, .{}).step);
    b.getInstallStep().dependOn(store_save_tests_step);

    // `inspect`, `export-bundle` and the size census (phase1.7_store-inspect-census): their own
    // test executable with the same hooked store sources; `UzPainter.exe` gets the store verbs.
    const store_inspect_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addStoreSources(b, store_inspect_tests_mod, &store_hook_flags);
    store_inspect_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{store_fault_source},
        .flags = &store_hook_flags,
    });
    store_inspect_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/store"),
        .files = &.{"inspect_test.cpp"},
        .flags = &store_hook_flags,
    });
    store_inspect_tests_mod.linkLibrary(uzp_core_lib);
    const store_inspect_tests_exe = b.addExecutable(.{
        .name = "uzp-store-inspect-tests",
        .root_module = store_inspect_tests_mod,
    });
    const store_inspect_tests_step = b.step("uzp-store-inspect-tests", "Build the native inspect, bundle and census tests of the project store");
    store_inspect_tests_step.dependOn(&b.addInstallArtifact(store_inspect_tests_exe, .{}).step);
    b.getInstallStep().dependOn(store_inspect_tests_step);

    // The settling evidence of 09 §7 end to end (phase1.8_project-store): its own test executable
    // with the same hooked store sources.
    const store_settle_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addStoreSources(b, store_settle_tests_mod, &store_hook_flags);
    store_settle_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{store_fault_source},
        .flags = &store_hook_flags,
    });
    store_settle_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/store"),
        .files = &.{"settle_test.cpp"},
        .flags = &store_hook_flags,
    });
    store_settle_tests_mod.linkLibrary(uzp_core_lib);
    const store_settle_tests_exe = b.addExecutable(.{
        .name = "uzp-store-settle-tests",
        .root_module = store_settle_tests_mod,
    });
    const store_settle_tests_step = b.step("uzp-store-settle-tests", "Build the native settling-evidence tests of the project store (09 §7)");
    store_settle_tests_step.dependOn(&b.addInstallArtifact(store_settle_tests_exe, .{}).step);
    b.getInstallStep().dependOn(store_settle_tests_step);
    // A Debug `UzPainter.exe` compiles the store with its test-only fault hooks, so the worker's
    // `test_fault` can end the worker inside a save (decision 151); every other build links the
    // hook-free library.
    if (optimize == .Debug) {
        addStoreSources(b, app_mod, &store_hook_flags);
        app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{store_fault_source}, .flags = &store_hook_flags });
    } else {
        app_mod.linkLibrary(store_lib);
    }

    // ── The compositor (phase1.5_compositor-tile-dag) ─────────────────────────────────────────
    // `src/evaluator/` joins `UzPainter.exe` (over the render layer and the document model) and
    // gets its own test executable; both carry `assets/templates/` beside them.

    embed_inputs.add(app_mod, "src", &evaluator_sources, &evaluator_flags);
    app_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &export_sources,
        .flags = &evaluator_flags,
    });
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{tinyexr_unit}, .flags = &cxx_flags });
    app_mod.linkLibrary(uzp_core_lib);
    // The native Python API (phase1.19) creates projects from meshes and re-derives the texturing
    // mesh of an export: the mesh importers join `UzPainter.exe`.
    const pyapi_flags = evaluator_flags ++ app_defines ++ [_][]const u8{
        if (optimize == .Debug) "-DUZP_HOST_FAULT_HOOKS=1" else "-DUZP_HOST_FAULT_HOOKS=0",
    };
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &pyapi_sources, .flags = &pyapi_flags });
    // `UzPainter.exe assets list [--parity]` (src/procedural/cli.h).
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{ "procedural/cli.cpp", "procedural/snapshot_cli.cpp", "procedural/snapshot_signature.cpp" }, .flags = &pyapi_flags });
    // The supervisor and worker roles (phase2.1). The worker's test-only fault hooks exist in a
    // Debug build only: ReleaseFast, ReleaseSafe and ReleaseSmall contain none of their code and
    // refuse `--test-faults` (decision 120). They reach the store's hooks to end the worker inside
    // a save (decision 151).
    const worker_hook_flags: []const []const u8 = if (optimize == .Debug) &.{ "-DUZP_WORKER_FAULT_HOOKS=1", "-DUZP_STORE_FAULT_HOOKS=1" } else &.{};
    const supervisor_flags = std.mem.concat(b.allocator, []const u8, &.{ &pyapi_flags, worker_hook_flags }) catch @panic("OOM");
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &supervisor_sources, .flags = supervisor_flags });
    // The bake parameter model the MCP Baking tools serve (decision 323).
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &bake_parameter_sources, .flags = &uzp_core_flags });
    embed_inputs.add(app_mod, "src", &bake_catalog_sources, &uzp_core_flags);
    // The CPU baker and the bake job (`bake_start`, decision 355).
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &bake_job_sources, .flags = &bake_flags });
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{ "bake/job_session.cpp", "bake/bake_plan.cpp", "bake/nearest_texel.cpp" }, .flags = &(pyapi_flags ++ bake_pins) });
    embed_inputs.add(app_mod, "src", &.{"bake/gpu_rays.cpp"}, &pyapi_flags);
    // The preview viewport and window (phase2.1_preview-viewport-window).
    embed_inputs.add(app_mod, "src", &(preview_sources ++ preview_host_sources), &pyapi_flags);
    app_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &preview_scene_sources, .flags = &pyapi_flags });
    app_mod.linkLibrary(mesh_lib);
    const install_templates = b.addInstallDirectory(.{
        .source_dir = b.path(templates_dir),
        .install_dir = .bin,
        .install_subdir = "assets/templates",
    });
    painter_step.dependOn(&install_templates.step);
    const install_export_presets = b.addInstallDirectory(.{
        .source_dir = b.path(export_presets_dir),
        .install_dir = .bin,
        .install_subdir = "assets/export-presets",
    });
    painter_step.dependOn(&install_export_presets.step);
    const install_procedural_assets = b.addInstallDirectory(.{
        .source_dir = b.path(procedural_assets_dir),
        .install_dir = .bin,
        .install_subdir = "assets/procedural",
    });
    painter_step.dependOn(&install_procedural_assets.step);
    const install_environments = b.addInstallDirectory(.{
        .source_dir = b.path(environments_dir),
        .install_dir = .bin,
        .install_subdir = "assets/environments",
    });
    painter_step.dependOn(&install_environments.step);
    const install_eyes = b.addInstallDirectory(.{
        .source_dir = b.path(eyes_dir),
        .install_dir = .bin,
        .install_subdir = "assets/eyes",
    });
    painter_step.dependOn(&install_eyes.step);
    const install_detail = b.addInstallDirectory(.{
        .source_dir = b.path(detail_dir),
        .install_dir = .bin,
        .install_subdir = "assets/detail",
    });
    painter_step.dependOn(&install_detail.step);
    const install_marks = b.addInstallDirectory(.{
        .source_dir = b.path(marks_dir),
        .install_dir = .bin,
        .install_subdir = "assets/marks",
    });
    painter_step.dependOn(&install_marks.step);
    const install_alphas = b.addInstallDirectory(.{
        .source_dir = b.path(alphas_dir),
        .install_dir = .bin,
        .install_subdir = "assets/alphas",
    });
    painter_step.dependOn(&install_alphas.step);

    // ── The folder users run (`docs/release-folder.md`) ───────────────────────────────────────────────

    // Emptied first, so that it holds this build and nothing of an earlier one. What `painter`
    // installs goes in as it is there, without debug files; test programs are not in that step.
    const release_step = b.step("release", "Write zig-out/release: the program as users run it, with its adapters and licences");
    if (optimize == .Debug) {
        release_step.dependOn(&b.addFail("the release folder needs an optimized build: zig build release -Doptimize=ReleaseFast").step);
    } else {
        const emptied = b.addRemoveDirTree(.{ .cwd_relative = b.getInstallPath(.prefix, release_dir) });
        const release_bin: std.Build.InstallDir = .{ .custom = release_dir ++ "/" ++ "bin" };
        const release_root: std.Build.InstallDir = .{ .custom = release_dir };
        const release_wheels = InstallWheels.create(b, b.path(wheels_dir), release_bin, "Lib/site-packages", windows);
        const release_bytecode = addBytecode(b, python, release_bin);
        release_bytecode.step.dependOn(&release_wheels.step);
        for ([_]*std.Build.Step{
            &release_wheels.step,
            &b.addInstallFileWithDir(b.path("LICENSE"), release_root, "LICENSE").step,
            &b.addInstallFileWithDir(b.path("NOTICE"), release_root, "NOTICE").step,
            &b.addInstallFileWithDir(b.path("MICROSOFT-TERMS.txt"), release_root, "MICROSOFT-TERMS.txt").step,
            &b.addInstallDirectory(.{ .source_dir = b.path("adapters"), .install_dir = release_root, .install_subdir = "adapters", .include_extensions = &.{ ".py", ".md" } }).step,
        }) |step| {
            step.dependOn(&emptied.step);
            release_step.dependOn(step);
        }
        var packages = b.build_root.handle.openDir("thirdparty", .{ .iterate = true }) catch |err|
            std.process.fatal("cannot read thirdparty: {s}", .{@errorName(err)});
        defer packages.close();
        var listed = packages.iterate();
        while (listed.next() catch |err| std.process.fatal("cannot read thirdparty: {s}", .{@errorName(err)})) |entry| {
            if (entry.kind != .directory) continue;
            const other_system = for (linux_packages) |name| {
                if (std.mem.eql(u8, name, entry.name)) break windows;
            } else false;
            if (other_system) continue;
            const licences = b.addInstallDirectory(.{
                .source_dir = b.path(b.fmt("thirdparty/{s}", .{entry.name})),
                .install_dir = release_root,
                .install_subdir = b.fmt("LICENSES/{s}", .{entry.name}),
                .include_extensions = &licence_files,
            });
            licences.step.dependOn(&emptied.step);
            release_step.dependOn(&licences.step);
        }
        for ([_]*std.Build.Step{ painter_step, capabilities_step }) |source| for (source.dependencies.items) |step| {
            const copy = if (step.cast(std.Build.Step.InstallArtifact)) |program|
                &b.addInstallArtifact(program.artifact, .{ .dest_dir = .{ .override = release_bin }, .pdb_dir = .disabled, .implib_dir = .disabled }).step
            else if (step.cast(std.Build.Step.InstallFile)) |file|
                &b.addInstallFileWithDir(file.source, release_bin, file.dest_rel_path).step
            else if (step.cast(std.Build.Step.InstallDir)) |dir| copy: {
                var options = dir.options;
                options.install_dir = release_bin;
                break :copy &b.addInstallDirectory(options).step;
            } else if (step == capabilities_step or step == &wheels_install.step or step == &bytecode.step)
                continue
            else
                std.debug.panic("the release folder does not know how to hold \"{s}\"", .{step.name});
            copy.dependOn(&emptied.step);
            release_bytecode.step.dependOn(copy);
        };
        release_step.dependOn(&release_bytecode.step);
    }

    const evaluator_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, evaluator_tests_mod);
    evaluator_tests_mod.addIncludePath(b.path("src"));
    evaluator_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/evaluator"),
        .files = &.{"evaluator_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(evaluator_tests_mod, "src", &evaluator_sources, &evaluator_flags);
    embed_inputs.add(evaluator_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    evaluator_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    evaluator_tests_mod.linkLibrary(core_lib);
    // The PNG decoder of bitmap sources (spng and zlib, compiled into `uzp_mesh`) and the mesh
    // importers of the UV-raster cases.
    evaluator_tests_mod.addIncludePath(b.path("thirdparty/spng/spng"));
    // zlib also inflates the hardware arithmetic tables (`src/evaluator/hwmath.h`).
    evaluator_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    evaluator_tests_mod.linkLibrary(mesh_lib);
    evaluator_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(evaluator_tests_mod, name);
    // File version resources (the DXC identity in the kernel cache key).
    linkWindowsLibrary(evaluator_tests_mod, "version");

    const evaluator_tests_exe = b.addExecutable(.{
        .name = "uzp-evaluator-tests",
        .root_module = evaluator_tests_mod,
    });
    const evaluator_tests_step = b.step("evaluator-tests", "Build the native tests of the compositor's tile DAG");
    evaluator_tests_step.dependOn(&b.addInstallArtifact(evaluator_tests_exe, .{}).step);
    for (dx_runtime) |step| evaluator_tests_step.dependOn(step);
    evaluator_tests_step.dependOn(&install_templates.step);
    b.getInstallStep().dependOn(evaluator_tests_step);

    // ── The procedural backend seam (phase3.1_proc-backend-seam) ─────────────────────────────
    // `src/procedural/` over the render layer: the seam, the HlslBackend host and the primitive
    // library, compiled without contraction like the evaluator (its CPU reference mirrors the
    // kernels bit for bit).
    const procedural_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, procedural_tests_mod);
    procedural_tests_mod.addIncludePath(b.path("src"));
    procedural_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/procedural"),
        .files = &.{"procedural_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(procedural_tests_mod, "src", &procedural_sources, &evaluator_flags);
    procedural_tests_mod.addIncludePath(b.path("thirdparty/tinyexr"));
    procedural_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    procedural_tests_mod.linkLibrary(mesh_lib);
    procedural_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "procedural/snapshot_signature.cpp", "export/exr_writer.cpp", "evaluator/arith.cpp", "evaluator/hwmath.cpp" },
        .flags = &evaluator_flags,
    });
    procedural_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{tinyexr_unit}, .flags = &cxx_flags });
    embed_inputs.add(procedural_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    procedural_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    procedural_tests_mod.linkLibrary(core_lib);
    // The admission case saves and reopens a project (items 3.1, 3.4, 3.6).
    procedural_tests_mod.linkLibrary(store_lib);
    procedural_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(procedural_tests_mod, name);
    linkWindowsLibrary(procedural_tests_mod, "version");
    const procedural_tests_exe = b.addExecutable(.{
        .name = "uzp-procedural-tests",
        .root_module = procedural_tests_mod,
    });
    const procedural_tests_step = b.step("procedural-tests", "Build the native tests of the procedural backend seam");
    procedural_tests_step.dependOn(&b.addInstallArtifact(procedural_tests_exe, .{}).step);
    for (dx_runtime) |step| procedural_tests_step.dependOn(step);
    b.getInstallStep().dependOn(procedural_tests_step);

    // ── The filter families (phase3.2_proc-filter-families, decision 328) ────────────────────
    // `src/procedural/filters.cpp` over the seam and the HLSL host, in its own test executable.
    const proc_filter_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, proc_filter_tests_mod);
    proc_filter_tests_mod.addIncludePath(b.path("src"));
    proc_filter_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/procedural"),
        .files = &.{"filters_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(proc_filter_tests_mod, "src", &(procedural_sources ++ procedural_filter_sources), &evaluator_flags);
    embed_inputs.add(proc_filter_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    proc_filter_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    // zlib inflates the evaluator's hardware arithmetic tables (`src/evaluator/hwmath.h`).
    proc_filter_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    proc_filter_tests_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/zlib"),
        .files = &zlib_sources,
        .flags = &.{"-std=c11"},
    });
    proc_filter_tests_mod.linkLibrary(core_lib);
    // `procedural_sources` holds the snapshot backend, which reads and records project planes.
    proc_filter_tests_mod.linkLibrary(store_lib);
    proc_filter_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(proc_filter_tests_mod, name);
    linkWindowsLibrary(proc_filter_tests_mod, "version");
    const proc_filter_tests_exe = b.addExecutable(.{
        .name = "uzp-proc-filter-tests",
        .root_module = proc_filter_tests_mod,
    });
    const proc_filter_tests_step = b.step("proc-filter-tests", "Build the native tests of the procedural filter families");
    proc_filter_tests_step.dependOn(&b.addInstallArtifact(proc_filter_tests_exe, .{}).step);
    for (dx_runtime) |step| proc_filter_tests_step.dependOn(step);
    b.getInstallStep().dependOn(proc_filter_tests_step);

    // ── The mesh-map generator families (phase3.2_proc-generator-families, decision 329) ──────
    // `src/procedural/generators.cpp` over the seam and the HLSL host, in its own test executable.
    const proc_generator_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, proc_generator_tests_mod);
    proc_generator_tests_mod.addIncludePath(b.path("src"));
    proc_generator_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/procedural"),
        .files = &.{"generators_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(proc_generator_tests_mod, "src", &(procedural_sources ++ procedural_generator_sources), &evaluator_flags);
    embed_inputs.add(proc_generator_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    proc_generator_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    proc_generator_tests_mod.linkLibrary(core_lib);
    // `procedural_sources` holds the snapshot backend, which reads and records project planes.
    proc_generator_tests_mod.linkLibrary(store_lib);
    proc_generator_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(proc_generator_tests_mod, name);
    linkWindowsLibrary(proc_generator_tests_mod, "version");
    const proc_generator_tests_exe = b.addExecutable(.{
        .name = "uzp-proc-generator-tests",
        .root_module = proc_generator_tests_mod,
    });
    const proc_generator_tests_step = b.step("proc-generator-tests", "Build the native tests of the procedural mesh-map generator families");
    proc_generator_tests_step.dependOn(&b.addInstallArtifact(proc_generator_tests_exe, .{}).step);
    for (dx_runtime) |step| proc_generator_tests_step.dependOn(step);
    b.getInstallStep().dependOn(proc_generator_tests_step);

    // ── The grunge and noise family (phase3.2_proc-grunge-families, decision 331) ────────────
    // `src/procedural/grunges.cpp` over the seam and the HLSL host, in its own test executable.
    const proc_grunge_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, proc_grunge_tests_mod);
    proc_grunge_tests_mod.addIncludePath(b.path("src"));
    proc_grunge_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/procedural"),
        .files = &.{"grunges_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(proc_grunge_tests_mod, "src", &(procedural_sources ++ procedural_grunge_sources), &evaluator_flags);
    embed_inputs.add(proc_grunge_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    proc_grunge_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    proc_grunge_tests_mod.linkLibrary(core_lib);
    // `procedural_sources` holds the snapshot backend, which reads and records project planes.
    proc_grunge_tests_mod.linkLibrary(store_lib);
    proc_grunge_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(proc_grunge_tests_mod, name);
    linkWindowsLibrary(proc_grunge_tests_mod, "version");
    const proc_grunge_tests_exe = b.addExecutable(.{
        .name = "uzp-proc-grunge-tests",
        .root_module = proc_grunge_tests_mod,
    });
    const proc_grunge_tests_step = b.step("proc-grunge-tests", "Build the native tests of the procedural grunge family");
    proc_grunge_tests_step.dependOn(&b.addInstallArtifact(proc_grunge_tests_exe, .{}).step);
    for (dx_runtime) |step| proc_grunge_tests_step.dependOn(step);
    b.getInstallStep().dependOn(proc_grunge_tests_step);

    // ── The material family (phase3.2_proc-material-families, decision 334) ──────────────────
    // `src/procedural/materials.cpp` over the seam and the HLSL host, in its own test executable.
    // The mesh importers (`uzp_mesh`) give the physical-size test real import reports.
    const proc_material_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, proc_material_tests_mod);
    proc_material_tests_mod.addIncludePath(b.path("src"));
    proc_material_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/procedural"),
        .files = &.{"materials_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(proc_material_tests_mod, "src", &(procedural_sources ++ procedural_material_sources), &evaluator_flags);
    embed_inputs.add(proc_material_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    proc_material_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    proc_material_tests_mod.linkLibrary(core_lib);
    // `procedural_sources` holds the snapshot backend, which reads and records project planes.
    proc_material_tests_mod.linkLibrary(store_lib);
    proc_material_tests_mod.linkLibrary(mesh_lib);
    proc_material_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(proc_material_tests_mod, name);
    linkWindowsLibrary(proc_material_tests_mod, "version");
    const proc_material_tests_exe = b.addExecutable(.{
        .name = "uzp-proc-material-tests",
        .root_module = proc_material_tests_mod,
    });
    const proc_material_tests_step = b.step("proc-material-tests", "Build the native tests of the procedural material family");
    proc_material_tests_step.dependOn(&b.addInstallArtifact(proc_material_tests_exe, .{}).step);
    for (dx_runtime) |step| proc_material_tests_step.dependOn(step);
    b.getInstallStep().dependOn(proc_material_tests_step);

    // ── The export plan compiler (phase1.15_export-plan-compiler) ─────────────────────────────
    // `src/export/` over the evaluator; CPU publication tests also run without a GPU, while
    // the backend diagnostic uses the same installed runtime as the render tests.
    const export_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, export_tests_mod);
    export_tests_mod.addIncludePath(b.path("src"));
    const export_hook_flags = evaluator_flags ++ [_][]const u8{"-DUZP_EXPORT_FAULT_HOOKS=1"};
    export_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/export"),
        .files = &.{
            "export_test.cpp",
            "snapshot_source_test.cpp",
        },
        .flags = &export_hook_flags,
    });
    export_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &(export_sources ++ [_][]const u8{ export_fault_source, "procedural/snapshot_signature.cpp" }),
        .flags = &export_hook_flags,
    });
    export_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{tinyexr_unit}, .flags = &cxx_flags });
    embed_inputs.add(export_tests_mod, "src", &evaluator_sources, &evaluator_flags);
    embed_inputs.add(export_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    export_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    export_tests_mod.linkLibrary(core_lib);
    export_tests_mod.addIncludePath(b.path("thirdparty/spng/spng"));
    export_tests_mod.addIncludePath(b.path("thirdparty/zlib"));
    export_tests_mod.addIncludePath(b.path("thirdparty/tinyexr"));
    export_tests_mod.addIncludePath(b.path("thirdparty/stb"));
    export_tests_mod.linkLibrary(mesh_lib);
    // The end-to-end export opens `.uzp` projects (`src/export/project_export.h`).
    export_tests_mod.linkLibrary(store_lib);
    export_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(export_tests_mod, name);
    linkWindowsLibrary(export_tests_mod, "version");
    const export_tests_exe = b.addExecutable(.{
        .name = "uzp-export-tests",
        .root_module = export_tests_mod,
    });
    const export_tests_step = b.step("export-tests", "Build the native tests of the export plan compiler");
    export_tests_step.dependOn(&b.addInstallArtifact(export_tests_exe, .{}).step);
    for (dx_runtime) |step| export_tests_step.dependOn(step);
    export_tests_step.dependOn(&install_templates.step);
    export_tests_step.dependOn(&install_export_presets.step);
    b.getInstallStep().dependOn(export_tests_step);

    // ── UzEngine textures (phase3.1_uze-uztexture-writer, decision 315) ──────────────────────
    // The BC encoder adapter over etcpak, the mip chains and the `.uztexture` writer as the
    // static library `uzp_texture`, CPU only. The export engine cooks the `.uztexture` normal
    // derivative of a plan file through it (decision 316), so every binary that compiles
    // `export_sources` links it: `UzPainter.exe`, `uzp-export-tests.exe` and `uzp-pyapi-tests.exe`.
    // The tests add our decoder and `.uztexture` reader; bcdec is only the differential oracle for
    // the decoder tests.
    const texture_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    texture_mod.addIncludePath(b.path("src"));
    texture_mod.addIncludePath(b.path(core_root));
    texture_mod.addIncludePath(b.path(core_root ++ "/" ++ "engine/rhi"));
    texture_mod.addIncludePath(b.path("thirdparty/etcpak"));
    texture_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &texture_sources,
        .flags = &uzp_core_flags,
    });
    texture_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/etcpak"),
        .files = &etcpak_sources,
        .flags = &etcpak_flags,
    });
    const texture_lib = b.addLibrary(.{
        .linkage = .static,
        .name = "uzp_texture",
        .root_module = texture_mod,
    });
    app_mod.linkLibrary(texture_lib);
    export_tests_mod.linkLibrary(texture_lib);
    const texture_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    texture_tests_mod.addIncludePath(b.path("src"));
    texture_tests_mod.addIncludePath(b.path(core_root));
    texture_tests_mod.addIncludePath(b.path(core_root ++ "/" ++ "engine/rhi"));
    texture_tests_mod.addIncludePath(b.path("thirdparty/etcpak"));
    texture_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/export"),
        .files = &.{ "texture_test.cpp", "uze_texture_check.cpp", "bc_decoder.cpp", "bc7_decoder.cpp", "bc_decoder_test.cpp" },
        .flags = &uzp_core_flags,
    });
    texture_tests_mod.addCSourceFiles(.{
        .root = b.path("thirdparty/etcpak"),
        .files = &.{"bcdec.c"},
        .flags = &.{"-std=c11"},
    });
    texture_tests_mod.linkLibrary(texture_lib);
    texture_tests_mod.linkLibrary(uzp_core_lib);
    const texture_tests_exe = b.addExecutable(.{
        .name = "uzp-texture-tests",
        .root_module = texture_tests_mod,
    });
    const texture_tests_step = b.step("uzp-texture-tests", "Build the native tests of the .uztexture texture path (BC encoder, mips, writer)");
    texture_tests_step.dependOn(&b.addInstallArtifact(texture_tests_exe, .{}).step);
    b.getInstallStep().dependOn(texture_tests_step);

    const dds_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    dds_tests_mod.addIncludePath(b.path("src"));
    dds_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/export"),
        .files = &.{"dds_test.cpp"},
        .flags = &uzp_core_flags,
    });
    dds_tests_mod.linkLibrary(texture_lib);
    dds_tests_mod.linkLibrary(uzp_core_lib);
    const dds_tests_exe = b.addExecutable(.{
        .name = "uzp-dds-tests",
        .root_module = dds_tests_mod,
    });
    const dds_tests_step = b.step("uzp-dds-tests", "Build the CPU DDS writer and cook tests");
    dds_tests_step.dependOn(&b.addInstallArtifact(dds_tests_exe, .{}).step);
    b.getInstallStep().dependOn(dds_tests_step);

    // ── The native Python API (phase1.19_pyapi-native-module) ─────────────────────────────────
    // `uzp-pyapi-tests.exe <script.py>` runs one script in the embedded interpreter with the
    // `uzpainter_native` module and prints its report (`tests/python/pyapi_runner.cpp`, the host of
    // `UzPainter.exe run`). It is installed with the embeddable CPython package, `assets/templates/`,
    // `assets/export-presets/` and `capabilities.json` beside it, as `UzPainter.exe` is; it
    // evaluates on the CPU only.
    const pyapi_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, pyapi_tests_mod);
    pyapi_tests_mod.addIncludePath(b.path("src"));
    addAppIncludePaths(b, pyapi_tests_mod);
    pyapi_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/python"),
        .files = &.{"pyapi_runner.cpp"},
        .flags = &pyapi_flags,
    });
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &pyapi_sources, .flags = &pyapi_flags });
    // `uzpainter_native.surface` (`python/bind_surface.cpp`).
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &(uv_sources ++ surface_sources ++ review_sources), .flags = &uv_flags });
    // `uzpainter_native.baking` binds the bake parameter model (`python/bind_baking.cpp`).
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &bake_parameter_sources, .flags = &uzp_core_flags });
    embed_inputs.add(pyapi_tests_mod, "src", &bake_catalog_sources, &uzp_core_flags);
    // `uzpainter_native.baking.start` runs the bake job on the CPU baker (decision 355).
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &bake_job_sources, .flags = &bake_flags });
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{ "bake/job_session.cpp", "bake/bake_plan.cpp", "bake/nearest_texel.cpp" }, .flags = &(pyapi_flags ++ bake_pins) });
    embed_inputs.add(pyapi_tests_mod, "src", &.{"bake/gpu_rays.cpp"}, &pyapi_flags);
    // The capture (`python/capture.cpp`) builds the preview's scene and pass.
    embed_inputs.add(pyapi_tests_mod, "src", &preview_sources, &evaluator_flags);
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &preview_scene_sources, .flags = &pyapi_flags });
    pyapi_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "python/interpreter.cpp", "python/uzpainter_module.cpp" },
        .flags = &(cxx_flags ++ [_][]const u8{"-DSPNG_STATIC"} ++ app_defines),
    });
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &export_sources, .flags = &evaluator_flags });
    pyapi_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{tinyexr_unit}, .flags = &cxx_flags });
    embed_inputs.add(pyapi_tests_mod, "src", &evaluator_sources, &evaluator_flags);
    embed_inputs.add(pyapi_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    pyapi_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    pyapi_tests_mod.linkLibrary(core_lib);
    pyapi_tests_mod.linkLibrary(store_lib);
    pyapi_tests_mod.linkLibrary(mesh_lib);
    pyapi_tests_mod.linkLibrary(uzp_core_lib);
    pyapi_tests_mod.linkLibrary(texture_lib);
    for (system_libraries) |name| linkWindowsLibrary(pyapi_tests_mod, name);
    linkWindowsLibrary(pyapi_tests_mod, "version");
    linkPython(b, pyapi_tests_mod);
    const pyapi_tests_exe = b.addExecutable(.{
        .name = "uzp-pyapi-tests",
        .root_module = pyapi_tests_mod,
    });
    const pyapi_tests_step = b.step("pyapi-tests", "Build the native Python API script runner with its interpreter");
    pyapi_tests_step.dependOn(&b.addInstallArtifact(pyapi_tests_exe, .{}).step);
    for (embree_files) |file| {
        pyapi_tests_step.dependOn(&b.addInstallBinFile(b.path(file[0]), file[1]).step);
    }
    installPython(b, pyapi_tests_step, windows);
    pyapi_tests_step.dependOn(&b.addInstallDirectory(.{
        .source_dir = b.path(facade_dir),
        .install_dir = .bin,
        .install_subdir = "python",
        .include_extensions = &facade_included,
    }).step);
    pyapi_tests_step.dependOn(&install_templates.step);
    pyapi_tests_step.dependOn(&install_export_presets.step);
    pyapi_tests_step.dependOn(&install_procedural_assets.step);
    pyapi_tests_step.dependOn(&install_environments.step);
    // `uzpainter_native.capabilities` reads the manifest beside the executable, as in `zig build painter`.
    pyapi_tests_step.dependOn(capabilities_step);
    b.getInstallStep().dependOn(pyapi_tests_step);

    // ── The preview viewport (phase2.1_preview-viewport-window) ───────────────────────────────
    // `uzp-preview-tests.exe <case> <work-dir>` (`tests/preview/preview_test.cpp`): the display
    // transform, the environment precomputation, the hand-over buffer and, on a DX12 adapter, the
    // `painter_viewport` pass and its regression goldens on the render-reference fixtures.
    const preview_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addCoreIncludePaths(b, preview_tests_mod);
    preview_tests_mod.addIncludePath(b.path("src"));
    addAppIncludePaths(b, preview_tests_mod);
    preview_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/preview"),
        .files = &.{"preview_test.cpp"},
        .flags = &evaluator_flags,
    });
    embed_inputs.add(preview_tests_mod, "src", &preview_sources, &evaluator_flags);
    preview_tests_mod.addCSourceFiles(.{ .root = b.path("src"), .files = &.{tinyexr_unit}, .flags = &cxx_flags });
    embed_inputs.add(preview_tests_mod, "src", &render_sources, &(cxx_flags ++ own_warning_flags));
    preview_tests_mod.addCSourceFiles(.{
        .root = b.path(core_root),
        .files = agility_sources,
        .flags = &cxx_flags,
    });
    preview_tests_mod.linkLibrary(core_lib);
    preview_tests_mod.linkLibrary(mesh_lib);
    preview_tests_mod.linkLibrary(uzp_core_lib);
    for (system_libraries) |name| linkWindowsLibrary(preview_tests_mod, name);
    linkWindowsLibrary(preview_tests_mod, "version");
    const preview_tests_exe = b.addExecutable(.{
        .name = "uzp-preview-tests",
        .root_module = preview_tests_mod,
    });
    const preview_tests_step = b.step("preview-tests", "Build the native tests of the preview viewport");
    preview_tests_step.dependOn(&b.addInstallArtifact(preview_tests_exe, .{}).step);
    for (dx_runtime) |step| preview_tests_step.dependOn(step);
    b.getInstallStep().dependOn(preview_tests_step);

    // ── The path tracer's sampling foundations (phase3.4_path-tracer-transport) ───────────────
    // `zig build pathtracer-tests` `uzp-pathtracer-tests.exe`: the CPU tests of the Owen-scrambled
    // Sobol sampler, the piecewise-constant 2D environment distribution and the Lambert lobe
    // (`src/render/pathtracer/`, `tests/render/pathtracer_test.cpp`). No GPU and no render core.
    // No fast-math and no contraction, so every float operation is one IEEE operation.
    const pathtracer_flags = uzp_core_flags ++ [_][]const u8{ "-fno-fast-math", "-ffp-contract=off" };
    const pathtracer_tests_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    pathtracer_tests_mod.addIncludePath(b.path("src"));
    pathtracer_tests_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{ "render/pathtracer/sobol.cpp", "render/pathtracer/environment_distribution.cpp", "render/pathtracer/bsdf.cpp" },
        .flags = &pathtracer_flags,
    });
    pathtracer_tests_mod.addCSourceFiles(.{
        .root = b.path("tests/render"),
        .files = &.{"pathtracer_test.cpp"},
        .flags = &pathtracer_flags,
    });
    const pathtracer_tests_exe = b.addExecutable(.{
        .name = "uzp-pathtracer-tests",
        .root_module = pathtracer_tests_mod,
    });
    const pathtracer_tests_step = b.step("pathtracer-tests", "Build the CPU tests of the path tracer's sampler, environment distribution and Lambert lobe");
    pathtracer_tests_step.dependOn(&b.addInstallArtifact(pathtracer_tests_exe, .{}).step);
    b.getInstallStep().dependOn(pathtracer_tests_step);
}

/// The project store's sources (`store_sources`, compiled with `flags`) with SQLite and zstd.
fn addStoreSources(b: *std.Build, mod: *std.Build.Module, flags: []const []const u8) void {
    mod.addIncludePath(b.path("src"));
    for (store_thirdparty_include_dirs) |dir| mod.addIncludePath(b.path(dir));
    mod.addCSourceFiles(.{ .root = b.path("src"), .files = &store_sources, .flags = flags });
    mod.addCSourceFiles(.{ .root = b.path("thirdparty/sqlite"), .files = &.{"sqlite3.c"}, .flags = &sqlite_flags });
    mod.addCSourceFiles(.{ .root = b.path("thirdparty/zstd/lib"), .files = &zstd_sources, .flags = &zstd_flags });
}

/// The files a source pulls in with `#embed`, as inputs of its object's cache key (decision 147).
///
/// Zig 0.15.2 learns an object's `#embed` targets, like its headers, from the compiler's
/// dependency file and hashes them after the compile (`Cache.addDepFilePost`). A target saved
/// while a build compiles its embedder is recorded with its new hash beside an object built from
/// the old bytes, and every later build reuses that object until the embedder itself changes
/// (decision 041's race, here on the shaders and tables edited during GPU iteration). So `add`
/// compiles each source that embeds a file on its own, with `-DUZP_EMBED_DIGEST=<hex>`: a SHA-256
/// over its targets' names and bytes, read when the build is configured, before any compile. New
/// bytes always select a new cache key. The targets come from the sources (quoted `#embed`
/// lines, resolved beside the embedding file as the compiler resolves them); `check` fails the
/// build when a C or C++ file under `src/` or `tests/` embeds a file without going through `add`.
const EmbedInputs = struct {
    b: *std.Build,
    /// The digest flag of each source passed to `add` (build-root relative, `/` separators);
    /// null when it embeds nothing.
    scanned: std.StringHashMapUnmanaged(?[]const u8) = .empty,

    const digest_define = "UZP_EMBED_DIGEST";
    const max_bytes = 256 * 1024 * 1024;
    const c_extensions = [_][]const u8{ ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp" };

    /// `mod.addCSourceFiles` of `files` under `root` (build-root relative), except that each file
    /// with an `#embed` is added alone with its digest define appended to `flags`.
    fn add(self: *EmbedInputs, mod: *std.Build.Module, root: []const u8, files: []const []const u8, flags: []const []const u8) void {
        const b = self.b;
        var plain: std.ArrayList([]const u8) = .empty;
        for (files) |file| {
            const rel = b.fmt("{s}/{s}", .{ root, file });
            const gop = self.scanned.getOrPut(b.allocator, rel) catch @panic("OOM");
            if (!gop.found_existing) gop.value_ptr.* = digestFlag(b, rel);
            if (gop.value_ptr.*) |flag| {
                const with_digest = std.mem.concat(b.allocator, []const u8, &.{ flags, &.{flag} }) catch @panic("OOM");
                mod.addCSourceFile(.{ .file = b.path(rel), .flags = with_digest });
            } else {
                plain.append(b.allocator, file) catch @panic("OOM");
            }
        }
        if (plain.items.len != 0) mod.addCSourceFiles(.{ .root = b.path(root), .files = plain.items, .flags = flags });
    }

    /// Fails the build when a C or C++ file under `src/` or `tests/` embeds a file but was not
    /// passed to `add`: its targets would not be part of any cache key.
    fn check(self: *EmbedInputs) void {
        const b = self.b;
        for ([_][]const u8{ "src", "tests" }) |top| {
            var dir = b.build_root.handle.openDir(top, .{ .iterate = true }) catch |err| switch (err) {
                error.FileNotFound => continue,
                else => std.process.fatal("cannot open {s}/: {s}", .{ top, @errorName(err) }),
            };
            defer dir.close();
            var walker = dir.walk(b.allocator) catch @panic("OOM");
            defer walker.deinit();
            while (walker.next() catch |err| std.process.fatal("cannot walk {s}/: {s}", .{ top, @errorName(err) })) |entry| {
                if (entry.kind != .file) continue;
                const extension = std.fs.path.extension(entry.basename);
                const is_c = for (c_extensions) |known| {
                    if (std.mem.eql(u8, extension, known)) break true;
                } else false;
                if (!is_c) continue;
                const rel = b.fmt("{s}/{s}", .{ top, entry.path });
                std.mem.replaceScalar(u8, rel, '\\', '/');
                if (self.scanned.contains(rel)) continue;
                var lines = std.mem.splitScalar(u8, readSource(b, rel), '\n');
                while (lines.next()) |line| {
                    if (embedTarget(rel, line) != null) std.process.fatal(
                        "{s} uses #embed but is not compiled through EmbedInputs.add in build.zig, so its embedded files are not part of its cache key (decision 147)",
                        .{rel},
                    );
                }
            }
        }
    }

    /// The `#embed` targets of each source passed to `add` that embeds a file, as written beside
    /// the source (inputs of its artifact's native input key, decision 394).
    fn targets(self: *EmbedInputs) std.StringHashMapUnmanaged([]const []const u8) {
        const b = self.b;
        var result: std.StringHashMapUnmanaged([]const []const u8) = .empty;
        var it = self.scanned.iterator();
        while (it.next()) |entry| {
            if (entry.value_ptr.* == null) continue;
            const rel = entry.key_ptr.*;
            const dir = std.fs.path.dirname(rel) orelse ".";
            var list: std.ArrayList([]const u8) = .empty;
            var lines = std.mem.splitScalar(u8, readSource(b, rel), '\n');
            while (lines.next()) |line| {
                const target = embedTarget(rel, line) orelse continue;
                list.append(b.allocator, b.fmt("{s}/{s}", .{ dir, target })) catch @panic("OOM");
            }
            result.put(b.allocator, rel, list.items) catch @panic("OOM");
        }
        return result;
    }

    /// `-DUZP_EMBED_DIGEST=<hex>` over the `#embed` targets of `rel`, or null when it has none.
    fn digestFlag(b: *std.Build, rel: []const u8) ?[]const u8 {
        const Sha256 = std.crypto.hash.sha2.Sha256;
        const dir = std.fs.path.dirname(rel) orelse ".";
        var hasher = Sha256.init(.{});
        var embeds = false;
        var lines = std.mem.splitScalar(u8, readSource(b, rel), '\n');
        while (lines.next()) |line| {
            const target = embedTarget(rel, line) orelse continue;
            const target_rel = b.fmt("{s}/{s}", .{ dir, target });
            const bytes = b.build_root.handle.readFileAlloc(b.allocator, target_rel, max_bytes) catch |err|
                std.process.fatal("{s}: cannot read the #embed target {s}: {s}", .{ rel, target_rel, @errorName(err) });
            var digest: [Sha256.digest_length]u8 = undefined;
            Sha256.hash(bytes, &digest, .{});
            hasher.update(target);
            hasher.update(&.{0});
            hasher.update(&digest);
            embeds = true;
        }
        if (!embeds) return null;
        var digest: [Sha256.digest_length]u8 = undefined;
        hasher.final(&digest);
        return b.fmt("-D{s}={s}", .{ digest_define, std.fmt.bytesToHex(digest[0..16], .lower) });
    }

    fn readSource(b: *std.Build, rel: []const u8) []const u8 {
        return b.build_root.handle.readFileAlloc(b.allocator, rel, max_bytes) catch |err|
            std.process.fatal("cannot read {s}: {s}", .{ rel, @errorName(err) });
    }

    /// The file name of an `#embed` directive line, or null when the line is not one. A directive
    /// whose target is not a quoted file name (`<...>`, a macro) fails the build: its file could
    /// not be found here.
    fn embedTarget(source: []const u8, line: []const u8) ?[]const u8 {
        var rest = std.mem.trimLeft(u8, line, " \t");
        if (!std.mem.startsWith(u8, rest, "#")) return null;
        rest = std.mem.trimLeft(u8, rest[1..], " \t");
        if (!std.mem.startsWith(u8, rest, "embed")) return null;
        rest = rest["embed".len..];
        if (rest.len == 0 or std.mem.indexOfScalar(u8, " \t\"<", rest[0]) == null) return null;
        rest = std.mem.trimLeft(u8, rest, " \t");
        if (rest.len > 1 and rest[0] == '"') {
            if (std.mem.indexOfScalar(u8, rest[1..], '"')) |end| return rest[1..][0..end];
        }
        std.process.fatal("{s}: only an #embed of a quoted file name is supported: {s}", .{ source, std.mem.trimRight(u8, line, "\r") });
    }
};

/// The commit `UzPainter.exe --version` names: the last one that changed what the program is built
/// from, so that the same sources give the same program. `unknown` outside a git checkout.
const SourceVersion = struct { commit: []const u8, uncommitted: bool };
fn sourceVersion(b: *std.Build) SourceVersion {
    const unknown: SourceVersion = .{ .commit = "unknown", .uncommitted = false };
    const root = b.build_root.path orelse ".";
    var status: u8 = undefined;
    const commit = b.runAllowFail(&([_][]const u8{ "git", "-C", root, "log", "-1", "--format=%H", "--" } ++ program_paths), &status, .Ignore) catch return unknown;
    const changes = b.runAllowFail(&([_][]const u8{ "git", "-C", root, "status", "--porcelain", "--" } ++ program_paths), &status, .Ignore) catch return unknown;
    const hash = std.mem.trim(u8, commit, " \r\n");
    if (hash.len == 0) return unknown;
    return .{ .commit = hash, .uncommitted = std.mem.trim(u8, changes, " \r\n").len != 0 };
}

/// Compiles the installed Python in `dir`.
fn addBytecode(b: *std.Build, python: []const u8, dir: std.Build.InstallDir) *std.Build.Step.Run {
    const run = b.addSystemCommand(&.{ python, "-I", "-m", "compileall", "-q", "-j", "0", "--invalidation-mode", "checked-hash" });
    run.setName("compile the bytecode of python and Lib/site-packages");
    run.addArg(b.getInstallPath(dir, "python"));
    run.addArg(b.getInstallPath(dir, "Lib/site-packages"));
    run.has_side_effects = true;
    return run;
}

/// Installs every wheel of a folder into `<dir>/<subdir>` the way an installer lays out a
/// wheel: its archive unpacked as is. The pinned wheels have no installation scheme besides
/// console scripts (`<name>.data/scripts/`, checked by `tools/vendoring/wheels.py`), which are
/// removed, as are `wheel_folders_not_installed`. The destination is emptied first, so files of
/// earlier pins never linger.
const InstallWheels = struct {
    step: std.Build.Step,
    source: std.Build.LazyPath,
    dir: std.Build.InstallDir,
    subdir: []const u8,
    /// Part of the file name of a wheel built for the other system.
    foreign: []const u8,

    fn create(b: *std.Build, source: std.Build.LazyPath, dir: std.Build.InstallDir, subdir: []const u8, windows: bool) *InstallWheels {
        const self = b.allocator.create(InstallWheels) catch @panic("OOM");
        self.* = .{
            .step = std.Build.Step.init(.{
                .id = .custom,
                .name = b.fmt("install wheels to {s}", .{subdir}),
                .owner = b,
                .makeFn = make,
            }),
            .source = source,
            .dir = dir,
            .subdir = subdir,
            .foreign = if (windows) "manylinux" else "win_amd64",
        };
        source.addStepDependencies(&self.step);
        return self;
    }

    fn make(step: *std.Build.Step, options: std.Build.Step.MakeOptions) !void {
        _ = options;
        const self: *InstallWheels = @fieldParentPtr("step", step);
        const b = step.owner;
        const dest_path = b.getInstallPath(self.dir, self.subdir);
        std.fs.cwd().deleteTree(dest_path) catch |err| {
            return step.fail("cannot empty {s}: {s}", .{ dest_path, @errorName(err) });
        };
        try std.fs.cwd().makePath(dest_path);
        var dest = try std.fs.cwd().openDir(dest_path, .{ .iterate = true });
        defer dest.close();
        var source = try std.fs.cwd().openDir(self.source.getPath2(b, step), .{ .iterate = true });
        defer source.close();
        var wheels = source.iterate();
        while (try wheels.next()) |entry| {
            if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, ".whl")) continue;
            if (std.mem.indexOf(u8, entry.name, self.foreign) != null) continue;
            var file = try source.openFile(entry.name, .{});
            defer file.close();
            var buffer: [64 * 1024]u8 = undefined;
            var reader = file.reader(&buffer);
            std.zip.extract(dest, &reader, .{}) catch |err| {
                return step.fail("cannot unpack {s}: {s}", .{ entry.name, @errorName(err) });
            };
        }
        // Console scripts are not installed: drop every `<name>.data` folder.
        var data_dirs: std.ArrayList([]const u8) = .empty;
        var installed = dest.iterate();
        while (try installed.next()) |entry| {
            if (entry.kind == .directory and std.mem.endsWith(u8, entry.name, ".data")) {
                try data_dirs.append(b.allocator, b.dupe(entry.name));
            }
        }
        for (data_dirs.items) |name| try dest.deleteTree(name);
        for (wheel_folders_not_installed) |name| try dest.deleteTree(name);
    }
};

/// The core's sources for the target: all of `core_sources` on Windows.
fn coreSources(b: *std.Build, windows: bool) []const []const u8 {
    if (windows) return &core_sources;
    var files: std.ArrayList([]const u8) = .empty;
    sources: for (core_sources) |file| {
        for (linux_core_excluded) |folder| if (std.mem.startsWith(u8, file, folder)) continue :sources;
        files.append(b.allocator, file) catch @panic("OOM");
    }
    files.append(b.allocator, "platform/windows/input.cpp") catch @panic("OOM");
    return files.items;
}

/// Links an import library of Windows; the target has none of them elsewhere.
fn linkWindowsLibrary(mod: *std.Build.Module, name: []const u8) void {
    if (mod.resolved_target.?.result.os.tag == .windows) mod.linkSystemLibrary(name, .{});
}

fn addCoreIncludePaths(b: *std.Build, mod: *std.Build.Module) void {
    inline for (core_include_dirs) |dir| mod.addIncludePath(b.path(core_root ++ "/" ++ dir));
    for (thirdparty_include_dirs) |dir| mod.addIncludePath(b.path(dir));
    if (mod.resolved_target.?.result.os.tag == .linux) for (linux_include_dirs) |dir| mod.addIncludePath(b.path(dir));
}

fn addAppIncludePaths(b: *std.Build, mod: *std.Build.Module) void {
    for (app_thirdparty_include_dirs) |dir| mod.addIncludePath(b.path(dir));
    const windows = mod.resolved_target.?.result.os.tag == .windows;
    mod.addIncludePath(b.path(if (windows) cpython_include_dir else linux_cpython_include_dir));
}

/// Links the embedded interpreter, which lies beside the executable on both systems.
fn linkPython(b: *std.Build, mod: *std.Build.Module) void {
    const windows = mod.resolved_target.?.result.os.tag == .windows;
    mod.addObjectFile(b.path(if (windows) python_import_library else linux_cpython_library));
    if (!windows) mod.addRPathSpecial("$ORIGIN");
}

/// The embedded interpreter's package and its module search path, beside the executable.
fn installPython(b: *std.Build, step: *std.Build.Step, windows: bool) void {
    if (windows) step.dependOn(&b.addInstallDirectory(.{
        .source_dir = b.path(cpython_package_dir),
        .install_dir = .bin,
        .install_subdir = "",
        .exclude_extensions = &cpython_package_excluded,
    }).step) else for (linux_cpython_files) |file| step.dependOn(&b.addInstallBinFile(b.path(file[0]), file[1]).step);
    step.dependOn(&b.addInstallBinFile(b.path(cpython_pth_file), "python313._pth").step);
}

# BUILD file for @m5gfx, the third_party/M5GFX submodule (see MODULE.bazel).
# Mirrors the m5gfx target in CMakeLists.txt. Paths are relative to the
# submodule root. The same file would serve an http_archive of M5GFX.

load("@rules_cc//cc:cc_library.bzl", "cc_library")

# On desktop, M5GFX needs a platform backend to compile. We only draw into
# in-memory canvases (M5Canvas), so no window or device is ever opened:
#  - Linux: the framebuffer backend (system headers only, no SDL).
#  - macOS: the SDL backend, with SDL2 from the Nix dev shell (@host_sdl2).
cc_library(
    name = "m5gfx",
    srcs = glob(
        [
            "src/**/*.c",
            "src/**/*.cpp",
        ],
        # The physical-display class (board detection, panel setup). The host
        # only uses in-memory canvases, and this file assumes SDL on every desktop.
        exclude = ["src/M5GFX.cpp"],
    ),
    hdrs = glob([
        "src/**/*.h",
        "src/**/*.hpp",
        "src/**/*.inl",
    ]),
    # Third-party: no warnings, no sanitizers (it does intentional misaligned
    # 16-bit stores, fine on the ESP32 and Apple silicon but UB to UBSan).
    copts = [
        "-w",
        "-fno-sanitize=all",
    ],
    defines = select({
        "@platforms//os:linux": ["LGFX_LINUX_FB"],
        "@platforms//os:macos": ["LGFX_SDL"],
    }),
    includes = ["src"],  # -isystem via external_include_paths (.bazelrc), like CMake's SYSTEM
    linkopts = select({
        "@platforms//os:linux": ["-lpthread"],
        "//conditions:default": [],
    }),
    # Some .c files are also #included by headers (lgfx_miniz.h includes lgfx_miniz.c).
    textual_hdrs = glob(["src/**/*.c"]),
    visibility = ["//visibility:public"],
    deps = select({
        "@platforms//os:macos": ["@host_sdl2//:sdl2"],
        "//conditions:default": [],
    }),
)

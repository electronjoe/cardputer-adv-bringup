"""Repositories that expose tools from the Nix dev shell (or the host) to Bazel.

These are deliberately not hermetic: they wrap whatever the dev shell puts on
PATH / PKG_CONFIG_PATH, just like CMakeLists.txt does. They are re-evaluated when
those variables change (for example after `nix flake update`), so the Nix
store paths they point at end up in Bazel's cache keys.
"""

def _sdl2_impl(rctx):
    # Read the variables through getenv so Bazel refetches when they change.
    rctx.getenv("PATH")
    rctx.getenv("PKG_CONFIG_PATH")
    if rctx.os.name.lower().find("mac") < 0:
        # Linux uses M5GFX's framebuffer backend; nothing to provide.
        rctx.file("BUILD.bazel", """\
load("@rules_cc//cc:cc_library.bzl", "cc_library")
cc_library(name = "sdl2", visibility = ["//visibility:public"])
""")
        return

    pkg_config = rctx.which("pkg-config")
    if not pkg_config:
        fail("pkg-config not found on PATH; run Bazel inside the Nix dev shell (`nix develop`)")

    def run(*args):
        res = rctx.execute([pkg_config] + list(args) + ["sdl2"])
        if res.return_code != 0:
            fail("pkg-config {} sdl2 failed:\n{}".format(" ".join(args), res.stderr))
        return res.stdout.strip().split(" ")

    includes = []
    defines = []
    for flag in run("--cflags"):
        if flag.startswith("-I"):
            # Link each include dir into the repo so the headers are declared inputs.
            name = "inc{}".format(len(includes))
            rctx.symlink(flag[2:], name)
            includes.append(name)
        elif flag.startswith("-D"):
            defines.append(flag[2:])
        elif flag:
            fail("unexpected flag from `pkg-config --cflags sdl2`: " + flag)
    linkopts = [f for f in run("--libs") if f]

    rctx.file("BUILD.bazel", """\
load("@rules_cc//cc:cc_library.bzl", "cc_library")

# Generated from `pkg-config --cflags --libs sdl2` in the Nix dev shell.
cc_library(
    name = "sdl2",
    hdrs = glob(["inc*/**/*.h"]),
    includes = {includes},
    defines = {defines},
    linkopts = {linkopts},
    visibility = ["//visibility:public"],
)
""".format(includes = repr(includes), defines = repr(defines), linkopts = repr(linkopts)))

host_sdl2 = repository_rule(implementation = _sdl2_impl, local = True)

def _tools_impl(rctx):
    rctx.getenv("PATH")
    clang_format = rctx.which("clang-format")
    if not clang_format:
        fail("clang-format not found on PATH; run Bazel inside the Nix dev shell (`nix develop`)")
    rctx.symlink(clang_format, "clang-format")
    rctx.file("BUILD.bazel", 'exports_files(["clang-format"])\n')

host_tools = repository_rule(implementation = _tools_impl, local = True)

def _host_ext_impl(_mctx):
    host_sdl2(name = "host_sdl2")
    host_tools(name = "host_tools")

host = module_extension(implementation = _host_ext_impl)

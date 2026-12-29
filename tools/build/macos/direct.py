"""Build an isolated Mac Direct test app from a packaged Ninja build.

Reuse the exact compile and link settings for the pinned Metal SDK. Only the
driver factory changes. The SDK checkout and the normal app stay untouched.
"""
import argparse
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
DIRECT = ROOT / "shared/renderer/direct"
MODULE = "librexgpu-xenos-metal.dylib"
FACTORY = "metal_xenos_graphics_driver.cpp.o"
LIBRARIES = ("libvulkan.1.dylib", "libshaderc_shared.dylib", "libSPIRV-Tools-shared.dylib")


def output(*args, cwd=None):
    return subprocess.check_output(args, cwd=cwd, text=True)


def run(*args, cwd=None):
    subprocess.run(args, cwd=cwd, check=True)


def build_driver(build, work, binary, includes, libraries, metal4=False):
    # Ninja lists the actual toolchain, SDK includes and linked libraries for
    # this build. Ignore the C++ precompiled header for the Objective-C++ copy.
    commands = output("ninja", "-t", "commands", "nhllegacy", cwd=build).splitlines()
    compile_cmd = shlex.split(next(c for c in commands if FACTORY + " -c " in c))
    link_line = next(c for c in commands if "-install_name @rpath/" + MODULE in c)
    link = shlex.split(next(c for c in link_line.split(" && ") if "-install_name" in c))
    source = (build / compile_cmd[-1]).read_text()
    native = "  return std::make_unique<::rex::graphics::metal::MetalCommandProcessor>"
    if source.count(native) != 1:
        raise RuntimeError("Unrecognized SDK command processor factory")
    hook = """  if (auto direct = TryDirect(this, title_info_, *physical_memory_, *write_watch_, *guest_interrupts_))
    return direct;
"""
    driver = work / "driver.mm"
    driver.write_text('#include "direct_command_processor.inc"\n' + source.replace(native, hook + native))
    flags = ["-I" + str(p) for p in [DIRECT, ROOT / "shared/gpu/macos", *includes]]
    end = compile_cmd.index("-MD")
    if "-Winvalid-pch" in compile_cmd:
        end = compile_cmd.index("-Winvalid-pch")
    if metal4:
        flags.extend(["-DRINKSIDE_METAL4=1", "-mmacosx-version-min=26.0"])
        link = ["-mmacosx-version-min=26.0" if a.startswith("-mmacosx-version-min=") else a for a in link]
    run(*compile_cmd[:end], *flags, "-fobjc-arc", "-Wno-missing-field-initializers",
        "-c", driver, "-o", work / "driver.o", cwd=build)

    objects = [work / "driver.o"]
    for name in () if metal4 else ("command_reader", "known_pipelines", "renderer", "shader_converter", "shader_store", "texture", "tool/compile"):
        src = DIRECT / (name + ".cpp")
        obj = work / (src.stem + ".o")
        run(compile_cmd[0], "-std=c++20", "-arch", "arm64", "-O3", "-DNDEBUG", *flags,
            "-c", src, "-o", obj)
        objects.append(obj)

    link[link.index("-o") + 1] = str(binary)
    index = next(i for i, value in enumerate(link) if value.endswith("/" + FACTORY))
    link[index:index + 1] = objects
    run(*link, *libraries, cwd=build)
    changes = []
    for entry in output("otool", "-l", binary).split("cmd LC_RPATH")[1:]:
        changes.extend(["-delete_rpath", entry.split("path ")[1].split(" (offset")[0]])
    run("install_name_tool", *changes, "-add_rpath", "@executable_path", binary)
    run("codesign", "-fs", "-", binary)


def bundle_driver(app, lib_dir):
    """Install the local driver and its relocated libraries in the helper."""
    name = "libvulkan_kosmickrisp.dylib"
    if not (lib_dir / name).is_file():
        return
    pending, copied = [name], set(LIBRARIES)
    while pending:
        item = pending.pop()
        if item in copied:
            continue
        source = lib_dir / item
        target = app / "Contents/MacOS" / item
        if target.exists():
            raise RuntimeError(f"Driver library conflicts with game library {item}")
        copied.add(item)
        for dependency in output("otool", "-L", source).splitlines()[2:]:
            path = dependency.strip().split(" (compatibility")[0]
            if path.startswith(("/System/", "/usr/lib/")):
                continue
            if not path.startswith(("@loader_path/", "@rpath/")):
                raise RuntimeError(f"Relocate {path} before packaging the driver")
            pending.append(Path(path).name)
        shutil.copyfile(source, target)
        run("codesign", "-fs", "-", target)
    # Vulkan resolves a relative ICD path from the manifest's directory.
    manifest = {"file_format_version": "1.0.1",
                "ICD": {"library_path": "../MacOS/" + name, "api_version": "1.3.0"}}
    (app / "Contents/Resources/kosmickrisp.json").write_text(json.dumps(manifest))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "out/macos")
    parser.add_argument("-I", "--include", type=Path, action="append", default=[])
    parser.add_argument("--lib", type=Path, required=True, help="Directory of local runtime dylibs")
    args = parser.parse_args()
    build = args.build.resolve()
    libraries = [args.lib.absolute() / name for name in LIBRARIES]
    for path in [build / "RinkSide.app/Contents/MacOS/nhllegacy", *libraries]:
        if not path.is_file():
            parser.error(f"Missing {path}")
    out = ROOT / "out/macos-direct"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as temp:
        work = Path(temp)
        app = work / "RinkSide Direct.app"
        shutil.copytree(build / "RinkSide.app", app, symlinks=True)
        bin_dir = app / "Contents/MacOS"
        for lib in libraries:
            shutil.copyfile(lib, bin_dir / lib.name)
            run("codesign", "-fs", "-", bin_dir / lib.name)
        bundle_driver(app, args.lib.absolute())
        build_driver(build, work, bin_dir / MODULE, [p.resolve() for p in args.include], libraries)
        run("codesign", "-fs", "-", app)
        run("codesign", "--verify", "--deep", "--strict", app)
        destination = out / app.name
        if destination.exists():
            destination.rename(work / "previous.app")
        app.rename(destination)
        print(destination)


if __name__ == "__main__":
    main()

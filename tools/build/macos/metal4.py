"""Package a Metal 4-only game helper, keeping the original macOS 15 bundle intact."""
import argparse
from pathlib import Path
import shutil
import tempfile

from direct import ROOT, DIRECT, MODULE, build_driver, output, run


def relocate(binary, folder, prefix, seen):
    changes = []
    for line in output("otool", "-L", binary).splitlines()[2:]:
        old = line.strip().split(" (compatibility")[0]
        if not any(name in old for name in ("libglslang", "libSPIRV-Tools", "libspirv-cross")):
            continue
        name = Path(old).name
        changes.extend(["-change", old, "@loader_path/" + name])
        if name not in seen:
            seen.add(name)
            dest = folder / name
            shutil.copyfile(prefix / "lib" / name, dest)
            relocate(dest, folder, prefix, seen)
    if binary.name != MODULE:
        changes.extend(["-id", "@rpath/" + binary.name])
    if changes:
        run("install_name_tool", *changes, binary)
    run("codesign", "-fs", "-", binary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, default=ROOT.parent / "tools/shaders")
    parser.add_argument("--build", type=Path, default=ROOT / "out/macos")
    args = parser.parse_args()
    prefix, build = args.prefix.resolve(), args.build.resolve()
    out = ROOT / "out/metal4"
    run("cmake", "-S", DIRECT / "metal4", "-B", out, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_PREFIX_PATH=" + str(prefix))
    run("cmake", "--build", out, "--target", "rinkside_metal4")
    libs = [out / "librinkside_metal4.a", "-L" + str(prefix / "lib"), "-lglslang",
            "-lglslang-default-resource-limits", "-lspirv-cross-msl", "-lspirv-cross-glsl", "-lspirv-cross-core"]
    with tempfile.TemporaryDirectory(dir=out) as temp:
        work = Path(temp)
        app = work / "RinkSide Metal 4.app"
        shutil.copytree(build / "RinkSide.app", app, symlinks=True)
        binary = app / "Contents/MacOS" / MODULE
        build_driver(build, work, binary, [], libs, metal4=True)
        relocate(binary, binary.parent, prefix, set())
        run("plutil", "-replace", "LSMinimumSystemVersion", "-string", "26.0", app / "Contents/Info.plist")
        run("codesign", "-fs", "-", app)
        run("codesign", "--verify", "--deep", "--strict", app)
        dest = out / app.name
        if dest.exists():
            dest.rename(work / "old.app")
        app.rename(dest)
        print(dest)


if __name__ == "__main__":
    main()

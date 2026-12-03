"""Package and verify completed Xcode products. Pass one or more configuration directories."""
import argparse
import filecmp
import os
import plistlib
from pathlib import Path
import stat
import subprocess
import tempfile


def verify_contents(products, extracted, names):
    expected = set()
    for name in names:
        entry = products / name
        expected.add(Path(name))
        if entry.is_dir():
            expected.update(path.relative_to(products) for path in entry.rglob("*"))
    actual = {path.relative_to(extracted) for path in extracted.rglob("*")}
    if expected != actual:
        raise ValueError(f"Archive paths differ from the products: {sorted(expected ^ actual)}")
    for relative in expected:
        source, copy = products / relative, extracted / relative
        mode = source.lstat().st_mode
        if mode != copy.lstat().st_mode:
            raise ValueError(f"Archive type or permissions differ: {relative}")
        if stat.S_ISREG(mode) and not filecmp.cmp(source, copy, shallow=False):
            raise ValueError(f"Archive contents differ: {relative}")
        if stat.S_ISLNK(mode) and os.readlink(source) != os.readlink(copy):
            raise ValueError(f"Archive link differs: {relative}")


def package(products):
    products = products.resolve()
    bundle = products / "NootedRed.kext"
    info = plistlib.loads((bundle / "Contents" / "Info.plist").read_bytes())
    executable = bundle / "Contents" / "MacOS" / info["CFBundleExecutable"]
    commands = subprocess.check_output(["xcrun", "otool", "-l", executable], text=True)
    signed = (bundle / "Contents" / "_CodeSignature").exists() or "LC_CODE_SIGNATURE" in commands
    verify_signature = ["codesign", "--verify", "--strict"]
    if signed:
        subprocess.run(verify_signature + [bundle], check=True)

    names = [bundle.name, "LICENSE", "README.md"]
    symbols = bundle.name + ".dSYM"
    if (products / symbols).is_dir():
        names.append(symbols)
    for name in names:
        if not (products / name).exists():
            raise FileNotFoundError(products / name)

    config = products.name.upper().replace(" ", "_")
    archive = products / f"{info['CFBundleName']}-{info['CFBundleVersion']}-{config}.zip"
    with tempfile.TemporaryDirectory(dir=products, prefix=".package-") as directory:
        candidate = Path(directory) / archive.name
        subprocess.run(["/usr/bin/zip", "-qry", candidate, *names], cwd=products, check=True)
        extracted = Path(directory) / "extracted"
        subprocess.run(["/usr/bin/unzip", "-q", candidate, "-d", extracted], check=True)
        verify_contents(products, extracted, names)
        if signed:
            subprocess.run(verify_signature + [extracted / bundle.name], check=True)
        os.replace(candidate, archive)
    print(f"Verified {archive} ({'signed' if signed else 'unsigned'} kext)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("products", type=Path, nargs="+", help="e.g. build/Release")
    for product_directory in parser.parse_args().products:
        package(product_directory)

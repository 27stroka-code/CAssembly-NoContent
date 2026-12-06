#!/usr/bin/env python3
"""Build a C99 or C11 mod using Zig's Clang cross-compiler."""
import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

sdk = Path(__file__).resolve().parent
cli = argparse.ArgumentParser(description=__doc__)
cli.add_argument("sources", nargs="+", type=Path)
cli.add_argument("-o", "--output", required=True, type=Path)
cli.add_argument("--zig", default=os.environ.get("ZIG", "zig"))
cli.add_argument("--std", choices=["c99", "c11"], default="c11")
args = cli.parse_args()
if args.output.suffix.lower() != ".wasm":
    cli.error("output file must have a .wasm extension")
args.output.parent.mkdir(exist_ok=True, parents=True)
# Publish only after a successful compile.
with TemporaryDirectory(dir=args.output.parent, prefix=".ca-build-") as work:
    temporary = Path(work) / args.output.name
    cmd = [args.zig, "cc", "-target", "wasm32-freestanding", "-mcpu=mvp",
           "-std=" + args.std, "-O2", "-Wall", "-Wextra", "-pedantic-errors",
           "-fno-builtin", "-nostdlib", "-I", str(sdk),
           "-Wl,--no-entry", "-Wl,--initial-memory=65536", "-Wl,--max-memory=65536",
           "-Wl,-z,stack-size=8192", "-fvisibility=hidden", "-rdynamic",
           "-Wl,--export=ca_setup", "-Wl,--export=ca_abi",
           "-Wl,--strip-all",
           *map(str, args.sources), str(sdk / "memory.c"), "-o", str(temporary)]
    try:
        status = subprocess.run(cmd).returncode
    except FileNotFoundError:
        cli.error(f'compiler not found: {args.zig}')
    if status:
        cli.exit(status)
    if temporary.stat().st_size > 32768:
        cli.error("compiled mod exceeds 32 KiB")
    temporary.replace(args.output)

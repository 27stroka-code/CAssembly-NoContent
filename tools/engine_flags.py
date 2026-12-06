"""Use the same bounded WAMR interpreter on desktop and inside WebAssembly."""
from argparse import ArgumentParser
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / "vendor/wamr/core"
DEFINES = [
    "NDEBUG", "CA_WAMR_STATIC", "WASM_RUNTIME_API_EXTERN=", "BH_MALLOC=wasm_runtime_malloc", "BH_FREE=wasm_runtime_free",
    "WASM_ENABLE_INTERP=1", "WASM_ENABLE_FAST_INTERP=0", "WASM_ENABLE_LABELS_AS_VALUES=0",
    "WASM_ENABLE_INSTRUCTION_METERING=1", "WASM_DISABLE_HW_BOUND_CHECK=1",
    "WASM_DISABLE_WAKEUP_BLOCKING_OP=1", "WASM_DISABLE_WRITE_GS_BASE=1",
    "WASM_ENABLE_BULK_MEMORY=1", "WASM_ENABLE_SHARED_MEMORY=0",
    "WASM_ENABLE_FAST_JIT=0", "WASM_ENABLE_JIT=0", "WASM_ENABLE_AOT=0",
    "WASM_ENABLE_LIBC_WASI=0", "WASM_ENABLE_LIBC_BUILTIN=0", "WASM_ENABLE_LOG=0",
]
INCLUDES = [
    ROOT / "src/wamr", CORE / "iwasm/include", CORE / "iwasm/common",
    CORE / "iwasm/interpreter", CORE / "shared/platform/include",
    CORE / "shared/utils", CORE / "shared/mem-alloc",
]


def sources():
    for sub in ("iwasm/common", "iwasm/interpreter", "shared/utils", "shared/mem-alloc", "shared/mem-alloc/ems"):
        yield from (p for p in sorted((CORE / sub).glob("*.c")) if p.name not in {"wasm_shared_memory.c", "bh_queue.c", "runtime_timer.c"})
    yield CORE / "iwasm/common/arch/invokeNative_general.c"
    yield ROOT / "src/wamr/platform.c"


def arguments(msvc=False, x64=False):
    define, include = ("/D", "/I") if msvc else ("-D", "-I")
    return [*(define + item for item in [*DEFINES, 'BUILD_TARGET_X86_64' if x64 else 'BUILD_TARGET_X86_32']), *(include + str(p) for p in INCLUDES), *map(str, sources())]


if __name__ == "__main__":
    cli = ArgumentParser()
    cli.add_argument("out", type=Path)
    cli.add_argument("--msvc", action="store_true")
    cli.add_argument("--x64", action="store_true")
    cli.add_argument("--objects", action="store_true")
    args = cli.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    items = [f"build/{x.stem}.obj" for x in sources()] if args.objects else arguments(args.msvc, args.x64)
    args.out.write_text("\n".join(f'"{item.replace(chr(92), "/")}"' for item in items)+"\n",
                        encoding="utf-8")



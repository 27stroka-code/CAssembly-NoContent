# WAMR embedding

Source: WebAssembly Micro Runtime 2.4.5, https://github.com/bytecodealliance/wasm-micro-runtime/tree/WAMR-2.4.5

The vendored subset omits JIT/AOT, WASI, threading, and platform-specific assembly.
Local changes guard the unused AOT header and suppress DLL export declarations in the static build.
The CAssembly platform adapter lives in src/wamr. See LICENSE for upstream terms.

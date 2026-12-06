# CAssembly NoContent

CAssembly is a compact NoContent sandbox with C99/C11 mods. Settings are stored in settings.ca and desktop sessions in session-1.ca through session-3.ca.

## Run the game

- **Windows.** Extract the whole archive and run CAssembly.exe from the extracted directory. Use the number keys to navigate the menu. Under **Settings → Renderer**, select Auto, CPU, GPU (OpenGL 2.1), or GPU (OpenGL 3.3). The 2.1 path uses GLSL 1.20 and requires framebuffer object support and at least two draw buffers. The 3.3 path uses uniform buffers and GLSL 3.30. If the selected backend cannot start, the game falls back to CPU rendering. To start with a specific mod, run `CAssembly.exe --play --mod mods/first-room.wasm`.
- **Linux.** Extract the archive and run `./CAssembly` from its directory. Interactive play uses the system framebuffer.
- **Web.** Serve the extracted Web archive over HTTP or HTTPS and open index.html. Use **Load mod (.wasm)** to select a compiled mod.
- **Android.** Install the APK and open **Mods** to select a compiled mod.

**First Room** recreates the standard concrete room from NoContent. Each new session starts with three cubes. Press **F** on desktop to push them. The separate first-room.wasm demo provides a different set of crates.

## Build the game

Building requires Python 3 and Zig 0.15.2. Set the ZIG environment variable to point to Zig for the Windows and Linux builds. Players can run the packaged game without these build tools.

- **Windows** — run `build.cmd` with Visual Studio C++ Build Tools, x86 support, and a Windows SDK.
- **Linux** — run `sh build-linux.sh` with a system C compiler. For cross-compilation, set CC and pass `--x86` or `--x64` for the target.
- **Web** — run `pwsh -File build-web.ps1 -Zig zig`.

The separate [mod SDK](sdk/README.md) documents the C API and includes a template and examples.

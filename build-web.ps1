param([string]$Zig = 'zig', [switch]$Android)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$out = Join-Path $here $(if ($Android) { 'build/android/web' } else { 'dist/web' })
$flags = @()
if ($Android) { $flags += '-DFA_MOBILE','-mcpu=mvp' }
New-Item -ItemType Directory -Path $out -Force | Out-Null
$exports = @('reset','set_quality','source','load_mod','features','push','frame','step','render_cpu','render_options','render_cost','render_fallback','render_height','wants_gpu','gpu_frame','gpu_scaled_frame','gpu_resolve','gpu_resolve_size','gpu_texture','room_concrete','gpu_size','mod_failed','mod_error','cpu_scaled_frame','cpu_depth') |
    ForEach-Object { "-Wl,--export=web_$_" }
$exports += '-Wl,--export=web_gpu_primary_tiles'
if ($Android) { $exports += '-Wl,--export=web_save_state','-Wl,--export=web_load_state','-Wl,--export=web_state_size' }
$sources = @('web','world','render','cmod') | ForEach-Object { Join-Path $here "src/$_.c" }
$rsp = Join-Path $here 'build/wamr-web.rsp'
python (Join-Path $here 'tools/engine_flags.py') $rsp
if ($LASTEXITCODE) { throw 'Failed to prepare interpreter options' }
python (Join-Path $here 'sdk/build_mod.py') --zig $Zig (Join-Path $here 'mods/first-room.c') -o (Join-Path $out 'first-room.wasm')
if ($LASTEXITCODE) { throw 'Bundled C mod build failed' }
& $Zig cc -target wasm32-wasi -mexec-model=reactor -O2 -s @flags @exports "@$rsp" @sources -o (Join-Path $out 'game.wasm')
if ($LASTEXITCODE) { throw "WASM build failed ($LASTEXITCODE)" }
Copy-Item -LiteralPath (Join-Path $here 'web/index.html'),(Join-Path $here 'web/game.js') -Destination $out

Copy-Item -LiteralPath (Join-Path $here 'android/gpu.js'),(Join-Path $here 'android/gpu.frag'),(Join-Path $here 'android/gpu_resolve.frag') -Destination $out

Copy-Item -LiteralPath (Join-Path $here 'vendor/wamr/LICENSE') -Destination (Join-Path $out 'WAMR-LICENSE.txt')

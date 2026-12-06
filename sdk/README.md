# CAssembly NoContent Mod SDK

## Build your first mod

1. Install Python 3 and Zig 0.15.2 on your development machine. Open template.c in your editor and put ca_mod.h next to it or add the SDK directory to the editor's include paths.
2. Run `python build_mod.py --std c99 template.c -o my-mod.wasm` from the SDK directory. Use `--std c11` for C11 or `--zig` to specify a compiler path.
3. On desktop, copy my-mod.wasm into mods and select it from **Mods** or pass `--mod mods/my-mod.wasm`. On Web and Android, select the same compiled file in the mod picker.

Include ca_mod.h, use `CA_MOD()`, and define `void ca_setup(void)`. Add `ca_tick` and `ca_contact` as needed. The header connects standard C to the WebAssembly ABI. Mods can use functions, structs, arrays, pointers, and floating-point arithmetic. The runtime supports freestanding C with basic memory helpers and provides no OS access or full standard library.

## Callbacks

| Function | When it runs |
| --- | --- |
| `ca_setup` | On mod load. Create boxes and lights here. |
| `ca_tick` | After the built-in physics step, 120 times per second. |
| `ca_contact` | After `ca_tick`, once per affected box per step. The contact mask combines floor, ceiling, and wall contacts. |

Desktop and Android saves include the mod's memory, so objects and C variables are available after restoring a session. Contact callbacks report velocity after collision handling. The vertical component has already been set to zero on a floor impact.

## API

| Function | Arguments and result |
| --- | --- |
| `ca_box_create(x,y,z,w,h,d)` | Takes center coordinates and dimensions in centimeters. Dimensions range from 12 to 240 cm. Returns a box handle. The scene holds up to 12 boxes. |
| `ca_light_create(x,y,z,r,g,b)` | Takes coordinates in centimeters and RGB channels from 0 to 255. Returns a light handle. The scene has four light slots, including built-in slots. |
| `ca_box_color(box,r,g,b)` | Sets RGB channels from 0 to 255. |
| `ca_box_velocity(box,axis)` | Returns velocity in cm/s. X, Y, and Z have indices 0, 1, and 2. |
| `ca_box_set_velocity(box,x,y,z)` | Sets velocity in cm/s, up to ±5000 per component. |
| `ca_box_impulse(box,x,y,z)` | Adds velocity in cm/s, up to ±1000 per component per call. |
| `ca_contact_box()`, `ca_contact_surfaces()` | Return the box handle and the `CA_FLOOR`, `CA_CEILING`, and `CA_WALL` mask in `ca_contact`. |
| `ca_input(axis)`, `ca_player_position(axis)` | Read the `CA_CONTROLS` button mask, `CA_FORWARD` or `CA_STRAFE` from −1000 to +1000, or the player's foot coordinates in centimeters during simulation callbacks. |
| `ca_map_property(property)`, `ca_map_param(name)` | Read the room width, height, and depth in centimeters, the ceiling flag, the light level in percent, or a map-defined parameter. |
| `ca_request_gpu()` | Requests hardware rendering from `ca_setup`. Availability depends on the backend and game settings. |

A desktop map consists of maps/name.map and maps/name.wasm. Copy examples/crate_yard.map and compile examples/crate_yard.c to get started. MAP-ROOM defines width, height, depth, ceiling, and light level. MAP-PARAM defines a parameter's name, minimum, maximum, and default. To launch the example with nine crates and an extra light, run `CAssembly.exe --play --map crate_yard --param CRATES=9 --param EXTRA_LIGHT=1`. Web and Android load mods into the base room.

## Errors and limits

Compiler diagnostics include the source file and line. The game reports the loading phase or callback name and the reason for the failure. Desktop builds also write callback failures to cassembly-errors.log. Source-level stack traces and line numbers inside optimized mods are currently unavailable.

A compiled mod can be up to 32 KiB. Each instance has 64 KiB of addressable memory, including the C stack. The interpreter allows 32,000 instructions for setup, 4096 per tick, and 2048 per contact callback. If loading fails, the current scene stays active. If a callback fails, the game rolls back mod changes from that step and continues simulating. Each scene supports one gameplay mod.

## Examples

- template.c creates and colors a box.
- examples/trampoline.c handles floor contacts and changes the box color as it rises and falls.
- examples/f32-bounce.c uses floating-point values for bounce and grip.
- examples/box-array.c configures three boxes with an array of structs.
- examples/crate_yard.c reads parameters from a custom map.
- examples/gpu-render.c requests hardware rendering.

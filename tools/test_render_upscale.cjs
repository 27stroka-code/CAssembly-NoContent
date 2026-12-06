"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");

const files = process.argv.slice(2);
assert.ok(files.length, "pass one or more game.wasm paths");
for (const file of files) {
    const game = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(file))).exports;
    game._initialize();
    game.web_set_quality(0);
    const mod = fs.readFileSync(path.join(path.dirname(file), "first-room.wasm"));
    function reset() {
        game.web_reset();
        new Uint8Array(game.memory.buffer, game.web_source(), mod.length).set(mod);
        assert.equal(game.web_load_mod(mod.length), 0);
    }
    function frame(height = 180, width = 320) {
        const pointer = game.web_render_cpu();
        assert.ok(pointer);
        const pixels = new Uint32Array(game.memory.buffer, pointer, width * height);
        assert.ok(pixels.some(c => c !== pixels[0]), "empty scene");
        assert.ok(pixels.every(c => c >>> 24 === 255), "non-opaque output");
        return Buffer.from(new Uint8Array(pixels.buffer, pixels.byteOffset, pixels.byteLength));
    }

    reset();
    game.web_render_options(0, 75, 0, 0, 60);
    const original = frame();
    game.web_features(1, 0, 0);
    assert.notDeepEqual(frame(), original, "First Room mirror did not change");
    game.web_features(1, 1, 0);
    game.web_render_options(1, 75, 20, 0, 60);
    assert.notDeepEqual(frame(), original);
    assert.equal(game.web_render_height(), 135);
    game.web_render_options(2, 75, 20, 0, 60);
    const first = frame();
    game.web_step(1 / 60, 12, 0, 1, 0, 0);
    assert.notDeepEqual(frame(), first);
    const changing = frame();
    game.web_step(1 / 60, 1250, 0, 0, 0, 0);
    assert.notDeepEqual(frame(), changing, "large camera cut");
    assert.equal(game.web_mod_failed(), 0);

    game.web_set_quality(1);
    frame(270, 480);
    assert.equal(game.web_render_height(), 203);
    game.web_set_quality(0);
    // Reinitializing the scene must produce exactly the original first sample
    // even when the last frame used a different resolution and camera.
    reset();
    assert.deepEqual(frame(), first);

    game.web_render_options(0, 75, 0, 1, 60);
    const coarse = frame();
    for (let i = 0; i < 8; i++) frame();
    assert.deepEqual(frame(), coarse, "First Room baked concrete changed across identical frames");
    game.web_render_options(0, 75, 0, 0, 60);
    assert.deepEqual(frame(), original);

    game.web_render_options(3, 75, 0, 0, 60);
    game.web_render_cost(35);
    for (let i = 0; i < 27; i++) frame();
    assert.equal(game.web_render_height(), 121, "Auto did not step down");
    game.web_render_cost(2);
    for (let i = 0; i < 130; i++) frame();
    assert.equal(game.web_render_height(), 162, "Auto did not recover");

    reset();
    game.web_set_quality(-1);
    game.web_render_options(2, 90, 0, 0, 60);
    const resolve = () => {
        assert.ok(game.web_cpu_scaled_frame());
        assert.ok(game.web_cpu_depth());
        return new Float32Array(game.memory.buffer, game.web_gpu_resolve(), game.web_gpu_resolve_size() / 4);
    };
    const initial = resolve();
    assert.deepEqual([...initial.subarray(0, 6)], [216, 122, 240, 135, 1, 0]);
    const depth = new Uint16Array(game.memory.buffer, game.web_cpu_depth(), 216 * 122);
    assert.ok(depth.some(sample => sample !== 0), "missing CPU reprojection depth");
    const jitter = initial[19];
    const following = resolve();
    assert.equal(following[5], 1, "CPU history was not reused");
    assert.notEqual(following[19], jitter, "CPU sample did not jitter");
    game.web_step(0, 1250, 0, 0, 0, 0);
    assert.equal(resolve()[5], 0, "history was kept after a camera cut");
    game.web_gpu_scaled_frame(16);
    assert.equal(resolve()[5], 0, "history was kept after switching geometry renderer");
    console.log(file + ": CPU resize, history, baked original concrete, Auto and WebGL resolve input passed");
}


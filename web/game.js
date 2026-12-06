"use strict";

const ui = {};
for (const id of ["view", "play", "quality", "gi", "mirror", "third", "mod", "file", "status", "fps"]) {
    ui[id] = document.getElementById(id);
}
const renderControls = ["upscale", "render-scale", "sharpen", "target-fps", "stream"]
    .map(id => document.getElementById(id));
let upscaleMode = 0;
const lockedToGame = () => !!document.pointerLockElement &&
    (document.pointerLockElement === ui.view || document.pointerLockElement.id === "gpu-view");
const context = ui.view.getContext("2d", { alpha: false });
const keys = new Set();
const fullHd = ui.quality.querySelector('option[value="4"]');
if (fullHd && matchMedia("(pointer: coarse) and (hover: none)").matches) fullHd.remove();
let game, frame, previous, elapsed = 0, count = 0, dx = 0, dy = 0;
let active = false, jump = false, nextFrame;
let drawCost = 0, cpuCost = 0;
const gpu720Intervals = [];

function setFeatures() {
    if (!game) return;
    game.web_features(ui.gi.checked, ui.mirror.checked, ui.third.checked);
    if (!active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
}

function setQuality() {
    if (!game) return;
    const q = Number(ui.quality.value);
    const dimensions = q === -1 ? [240, 135] : [[320, 180], [480, 270], [640, 360], [1280, 720], [1920, 1080]][q];
    [ui.view.width, ui.view.height] = dimensions;
    frame = null;
    game.web_set_quality(q);
    if (!active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
}

function setRenderOptions() {
    if (renderControls.some(control => !control)) return;
    const [mode, scale, sharp, target, stream] = renderControls;
    upscaleMode = Number(mode.value);
    scale.disabled = Number(mode.value) === 0 || Number(mode.value) === 3;
    sharp.disabled = Number(mode.value) === 0;
    target.disabled = Number(mode.value) !== 3;
    if (game && game.web_render_options)
        game.web_render_options(+mode.value, +scale.value, +sharp.value, stream.checked, +target.value);
}

function draw(seconds) {
    const touch = window.forthTouch;
    const forward = Number(keys.has("KeyW")) - Number(keys.has("KeyS"));
    const strafe = Number(keys.has("KeyD")) - Number(keys.has("KeyA"));
    const control = (jump ? 1 : 0) |
        (keys.has("ShiftLeft") || keys.has("ShiftRight") ? 2 : 0) |
        (keys.has("KeyZ") || keys.has("ControlLeft") || keys.has("ControlRight") ? 4 : 0);
    const look = Math.min(seconds, 0.1) * 900;
    game.web_step(seconds, dx + (touch ? touch.look.x * look : 0),
        dy + (touch ? touch.look.y * look : 0), touch && touch.move.y ? -touch.move.y : forward,
        (touch && touch.move.x) || strafe, control | (touch ? touch.buttons() : 0));
    if (touch) touch.jump = false;
    const physicsFault = game.web_mod_failed();
    const gpu = window.forthGpu;
    const started = performance.now();
    let cpuMs = 0;
    const presented = gpu && gpu.draw(game, ui.view.width, ui.view.height, upscaleMode, seconds * 1000);
    if (presented) {
        cpuMs = gpu.cpuMs;
    } else {
        if (game.web_render_fallback) game.web_render_fallback(upscaleMode >= 2);
        const cpuStarted = performance.now();
        const pointer = game.web_render_cpu();
        cpuMs = performance.now() - cpuStarted;
        if (pointer === 0) {
            pause();
            ui.status.textContent = "Not enough memory for this resolution.";
            return false;
        }
        const memory = game.memory.buffer;
        if (!frame || frame.data.buffer !== memory || frame.data.byteOffset !== pointer) {
            const { width, height } = ui.view;
            frame = new ImageData(new Uint8ClampedArray(memory, pointer, width * height * 4), width, height);
        }
        context.putImageData(frame, 0, 0);
    }
    document.body.classList.toggle("upscaled-720", upscaleMode !== 0 && ui.view.height === 720);
    if (game.web_render_cost) game.web_render_cost(cpuMs);
    cpuCost += cpuMs;
    drawCost += performance.now() - started;
    dx = dy = 0;
    jump = false;
    if (physicsFault) ui.status.textContent = "C mod disabled. " + readDiagnostic(game.web_mod_error());
    return true;
}

function tick(time) {
    if (!active) return;
    const seconds = previous === undefined ? 0 : (time - previous) / 1000;
    previous = time;
    try {
        if (!draw(seconds)) {
            if (window.forthMenu) window.forthMenu.gameFailed(ui.status.textContent);
            return;
        }
    } catch (error) {
        if (!window.forthMenu) throw error;
        window.forthMenu.gameFailed(error.message);
    }
    if (!active) return;
    elapsed += seconds;
    count++;
    const backend = window.forthGpu?.backend || "CPU";
    const trackGpu720 = ui.view.height === 720 && backend.startsWith("GPU");
    if (trackGpu720 && seconds > 0) gpu720Intervals.push(seconds * 1000);
    if (elapsed >= .7) {
        const gpu = window.forthGpu;
        const inputHeight = gpu?.height || game.web_render_height();
        const fps = count / elapsed;
        const cpuMs = (cpuCost / count).toFixed(1);
        ui.fps.textContent = fps.toFixed(fps < 10 ? 1 : 0) + " FPS · " + backend +
            (backend === "CPU" && upscaleMode >= 2 ? " (Spatial)" : "") +
            (inputHeight && inputHeight !== ui.view.height ? " · " + inputHeight + "p source" : "");
        if (trackGpu720 && gpu720Intervals.length) {
            gpu720Intervals.sort((a, b) => a - b);
            const p95 = gpu720Intervals[Math.ceil(.95 * gpu720Intervals.length) - 1];
            ui.fps.textContent += " · 720p · " + p95.toFixed(1) + " ms p95";
        }
        ui.fps.title = cpuMs + " ms CPU render · " +
            (drawCost / count).toFixed(2) + " ms render and submit";
        elapsed = count = drawCost = cpuCost = 0;
        gpu720Intervals.length = 0;
    }
    nextFrame = requestAnimationFrame(tick);
}

function play() {
    if (!game) return;
    if (!active) {
        active = true;
        previous = undefined;
        cpuCost = drawCost = 0;
        ui.play.textContent = "Pause";
        ui.play.blur();
        nextFrame = requestAnimationFrame(tick);
    }
    const pointerTarget = window.forthGpu?.height ? document.getElementById("gpu-view") : ui.view;
    if (!window.forthTouch && !lockedToGame() && pointerTarget.requestPointerLock) {
        Promise.resolve(pointerTarget.requestPointerLock()).catch(() => {});
    }
}

function pause() {
    cancelAnimationFrame(nextFrame);
    active = false;
    previous = undefined;
    keys.clear();
    if (window.forthTouch) window.forthTouch.clear();
    jump = false;
    dx = dy = elapsed = count = drawCost = cpuCost = 0;
    gpu720Intervals.length = 0;
    ui.play.textContent = "Play";
    ui.fps.textContent = "";
}

function readDiagnostic(pointer) {
    const data = new Uint8Array(game.memory.buffer, pointer, 192);
    const end = data.indexOf(0);
    return new TextDecoder().decode(end < 0 ? data : data.subarray(0, end));
}

function loadMod(bytes, label) {
    if (bytes.length > 32768) throw new Error("C mods are limited to 32 KiB.");
    new Uint8Array(game.memory.buffer, game.web_source(), bytes.length).set(bytes);
    const error = game.web_load_mod(bytes.length);
    if (error) throw new Error(readDiagnostic(error));
    ui.status.textContent = label;
    if (!active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
}

ui.play.addEventListener("click", () => {
    if (!active) play();
    else {
        pause();
        if (document.pointerLockElement) document.exitPointerLock();
    }
});
ui.view.addEventListener("click", play);
document.addEventListener("pointerlockchange", () => {
    if (!window.forthTouch && !lockedToGame()) pause();
});
document.addEventListener("mousemove", e => {
    if (active && lockedToGame()) {
        dx += e.movementX;
        dy += e.movementY;
    }
});
window.addEventListener("blur", () => {
    keys.clear();
    if (window.forthTouch) window.forthTouch.clear();
});
document.addEventListener("visibilitychange", () => {
    if (document.hidden && active) pause();
});
window.addEventListener("keydown", e => {
    if (!active || (!lockedToGame() && /^(BUTTON|SELECT|INPUT)$/.test(e.target.tagName))) return;
    if (!["KeyW", "KeyA", "KeyS", "KeyD", "Space", "KeyF", "KeyC", "KeyZ", "ShiftLeft", "ShiftRight", "ControlLeft", "ControlRight"].includes(e.code)) return;
    e.preventDefault();
    keys.add(e.code);
    if (e.repeat) return;
    if (e.code === "Space") jump = true;
    if (e.code === "KeyF") game.web_push();
    if (e.code === "KeyC") {
        ui.third.checked = !ui.third.checked;
        setFeatures();
    }
});
window.addEventListener("keyup", e => keys.delete(e.code));
for (const feature of ["gi", "mirror", "third"]) ui[feature].addEventListener("change", setFeatures);
ui.quality.addEventListener("change", setQuality);
if (renderControls.every(Boolean)) {
    try {
        const saved = JSON.parse(localStorage.getItem("cassembly-render-options") || "null");
        if (Array.isArray(saved) && saved.length === 5) renderControls.forEach((control, i) => {
            if (control.type === "checkbox") control.checked = saved[i] === true;
            else if (control.tagName !== "SELECT" || [...control.options].some(option => option.value === saved[i]))
                control.value = saved[i];
        });
    } catch (_) {}
    for (const control of renderControls) control.addEventListener("change", () => {
        setRenderOptions();
        try {
            localStorage.setItem("cassembly-render-options", JSON.stringify(
                renderControls.map(input => input.type === "checkbox" ? input.checked : input.value)));
        } catch (_) {}
        if (game && !active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
    });
}
ui.mod.addEventListener("click", () => ui.file.click());
ui.file.addEventListener("change", async () => {
    const file = ui.file.files[0];
    if (!file) return;
    try {
        if (file.size > 32768) throw new Error("C mods are limited to 32 KiB.");
        const bytes = await new Promise((resolve, reject) => {
            const reader = new FileReader();
            reader.onload = () => resolve(reader.result);
            reader.onerror = () => reject(reader.error);
            reader.readAsArrayBuffer(file);
        });
        loadMod(new Uint8Array(bytes), file.name);
        if (game.web_wants_gpu()) window.forthGpu?.enable();
        if (window.forthMenu) window.forthMenu.modResult(file.name);
    } catch (error) {
        ui.status.textContent = error.message;
        if (window.forthMenu) window.forthMenu.modResult(null, error.message);
    } finally {
        ui.file.value = "";
    }
});

async function asset(path, id) {
    const inline = document.getElementById(id);
    if (inline) return Uint8Array.from(atob(inline.textContent.trim()), c => c.charCodeAt(0));
    const response = await fetch(path);
    return response.ok ? new Uint8Array(await response.arrayBuffer()) : null;
}

async function init() {
    const binary = await asset("./game.wasm", "embedded-wasm");
    if (!binary) throw new Error("Could not load the game.");
    const { instance } = await WebAssembly.instantiate(binary, {});
    game = instance.exports;
    if (game._initialize) game._initialize();
    game.web_reset();
    setRenderOptions();
    setQuality();
    ui.status.textContent = "First Room";
    ui.play.disabled = false;
    ui.mod.disabled = false;
    if (window.forthMenu) window.forthMenu.ready();
}
init().catch(error => {
    ui.status.textContent = error.message;
    if (window.forthMenu) window.forthMenu.failed(error.message);
});

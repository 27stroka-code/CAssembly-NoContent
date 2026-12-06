(function () {
    "use strict";
    const canvas = document.getElementById("gpu-view");
    const setting = document.getElementById("gpu-setting");
    const compatibility = document.getElementById("gpu-compatibility");
    let gl, program, uniforms, texture, roomTexture, primaryTiles, frameData;
    let uploadedTiles;
    const tiledPrograms = [undefined, undefined];
    let backend = "CPU", cpuMs = 0;
    const vertexSource = `#version 300 es
        void main() {
            vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
            gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
        }`;

    function showGpu(show) {
        canvas.hidden = !show;
        ui.view.hidden = show;
    }

    function fallback(error) {
        failed = true;
        if (gl && !gl.isContextLost()) {
            releaseTargets();
            gl.deleteBuffer(resolveBuffer || null);
            gl.deleteProgram(resolveProgram || null);
            gl.deleteBuffer(uniforms || null);
            gl.deleteTexture(texture || null);
            gl.deleteTexture(roomTexture || null);
            gl.deleteTexture(primaryTiles || null);
            gl.deleteProgram(program || null);
            for (const tiled of tiledPrograms) gl.deleteProgram(tiled || null);
        }
        program = uniforms = texture = roomTexture = primaryTiles = frameData = resolveProgram = resolveBuffer = targets = null;
        uploadedTiles = null;
        tiledPrograms.fill(undefined);
        backend = "CPU";
        showGpu(false);
        if (error) console.warn("WebGL fallback:", error.message);
    }

    function shader(type, source) {
        const object = gl.createShader(type);
        gl.shaderSource(object, source);
        gl.compileShader(object);
        if (!gl.getShaderParameter(object, gl.COMPILE_STATUS)) {
            const reason = gl.getShaderInfoLog(object);
            gl.deleteShader(object);
            throw new Error(reason);
        }
        return object;
    }


    function source(id, file) {
        const inline = document.getElementById(id);
        return inline ? Promise.resolve(inline.textContent) : fetch(file).then(response => {
            if (!response.ok) throw new Error("Shader unavailable: " + file);
            return response.text();
        });
    }

    let shaders, loadError, resolveProgram, resolveBuffer, sourceUniform, targets, inputHeight = 0, failed = false;
    Promise.all([source("gpu-fragment", "./gpu.frag"), source("gpu-resolve", "./gpu_resolve.frag")])
        .then(code => {
            shaders = code;
            if (game && !active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
        }, error => { loadError = error; });

    function createProgram(vertex, fragment) {
        const vs = shader(gl.VERTEX_SHADER, vertex);
        let fs, linked;
        try {
            fs = shader(gl.FRAGMENT_SHADER, fragment);
            linked = gl.createProgram();
            gl.attachShader(linked, vs);
            gl.attachShader(linked, fs);
            gl.linkProgram(linked);
            if (!gl.getProgramParameter(linked, gl.LINK_STATUS))
                throw new Error(gl.getProgramInfoLog(linked));
            return linked;
        } catch (error) {
            if (linked) gl.deleteProgram(linked);
            throw error;
        } finally {
            gl.deleteShader(vs);
            if (fs) gl.deleteShader(fs);
        }
    }

    function uniformBuffer(linked, blockName, bytes, binding) {
        const index = gl.getUniformBlockIndex(linked, blockName);
        if (gl.getActiveUniformBlockParameter(linked, index, gl.UNIFORM_BLOCK_DATA_SIZE) !== bytes)
            throw new Error("Wasm and GPU uniform layouts differ (" + blockName + ")");
        gl.uniformBlockBinding(linked, index, binding);
        const buffer = gl.createBuffer();
        gl.bindBuffer(gl.UNIFORM_BUFFER, buffer);
        gl.bufferData(gl.UNIFORM_BUFFER, bytes, gl.DYNAMIC_DRAW);
        gl.bindBufferBase(gl.UNIFORM_BUFFER, binding, buffer);
        return buffer;
    }

    function releaseTargets() {
        if (!targets) return;
        for (const texture of [targets.color, ...targets.depth, ...targets.history]) gl.deleteTexture(texture);
        for (const fbo of [...targets.ray, ...targets.present]) gl.deleteFramebuffer(fbo);
        targets = null;
    }

    function resizeTargets(sw, sh, w, h, cpu, temporal) {
        if (targets && targets.sw === sw && targets.sh === sh && targets.w === w && targets.h === h &&
            targets.cpu === cpu && targets.temporal === temporal)
            return false;
        releaseTargets();
        targets = { sw, sh, w, h, cpu, temporal, back: 0, ray: [], depth: [], history: [], present: [] };
        function createTexture(width, height, format = gl.RGBA8, filter = gl.NEAREST) {
            const tex = gl.createTexture();
            gl.bindTexture(gl.TEXTURE_2D, tex);
            gl.texStorage2D(gl.TEXTURE_2D, 1, format, width, height);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
            return tex;
        }
        function attachTarget(list, color, depth) {
            const fbo = gl.createFramebuffer();
            list.push(fbo);
            gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
            gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, color, 0);
            if (depth) {
                gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT1, gl.TEXTURE_2D, depth, 0);
                gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1]);
            }
            if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE)
                throw new Error("GPU upscaling target unavailable");
        }
        targets.color = createTexture(sw, sh, gl.RGBA8, gl.LINEAR);
        if (temporal) {
            for (let i = 0; i < 2; i++) {
                const depth = createTexture(sw, sh, gl.RG8);
                const history = createTexture(w, h, gl.RGBA8, gl.LINEAR);
                targets.depth.push(depth);
                targets.history.push(history);
                if (!cpu) attachTarget(targets.ray, targets.color, depth);
                attachTarget(targets.present, history);
            }
        } else if (!cpu) {
            attachTarget(targets.ray, targets.color);
        }
        return true;
    }

    function scaledFrame(engine, width, height, milliseconds, cpu) {
        const started = performance.now();
        const pointer = cpu ? engine.web_cpu_scaled_frame() : engine.web_gpu_scaled_frame(milliseconds);
        cpuMs = cpu ? performance.now() - started : 0;
        if (!pointer) return false;
        const buffer = engine.memory.buffer;
        const parameters = new Float32Array(buffer, engine.web_gpu_resolve(), engine.web_gpu_resolve_size() / 4);
        const [sw, sh] = parameters;
        const temporal = parameters[4] > .5;
        const resized = resizeTargets(sw, sh, width, height, cpu, temporal);
        if (resized) parameters[5] = 0;
        const next = temporal ? 1 - targets.back : 0;
        if (cpu) {
            gl.activeTexture(gl.TEXTURE0);
            gl.bindTexture(gl.TEXTURE_2D, targets.color);
            gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, sw, sh, gl.RGBA, gl.UNSIGNED_BYTE,
                new Uint8Array(buffer, pointer, sw * sh * 4));
            const depth = temporal ? engine.web_cpu_depth() : 0;
            if (depth) {
                gl.bindTexture(gl.TEXTURE_2D, targets.depth[next]);
                gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, sw, sh, gl.RG, gl.UNSIGNED_BYTE,
                    new Uint8Array(buffer, depth, sw * sh * 2));
            }
        } else {
            gl.bindFramebuffer(gl.FRAMEBUFFER, targets.ray[next]);
            gl.viewport(0, 0, sw, sh);
            drawWorld(engine, pointer, sw, sh, temporal);
        }

        gl.bindFramebuffer(gl.FRAMEBUFFER, temporal ? targets.present[next] : null);
        gl.viewport(0, 0, width, height);
        gl.useProgram(resolveProgram);
        gl.uniform1i(sourceUniform, cpu);
        gl.bindBuffer(gl.UNIFORM_BUFFER, resolveBuffer);
        gl.bufferSubData(gl.UNIFORM_BUFFER, 0, parameters);
        const color = targets.color;
        [color, targets.depth[next] || color, targets.history[targets.back] || color, targets.depth[targets.back] || color]
            .forEach((tex, unit) => {
                gl.activeTexture(gl.TEXTURE0 + unit);
                gl.bindTexture(gl.TEXTURE_2D, tex);
            });
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        if (temporal) {
            gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, null);
            gl.blitFramebuffer(0, 0, width, height, 0, 0, width, height, gl.COLOR_BUFFER_BIT, gl.NEAREST);
            gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
        }
        targets.back = next;
        inputHeight = sh;
        return true;
    }

    function drawScene(engine, pointer, shaderProgram, vertices) {
        const memory = engine.memory.buffer;
        if (!frameData || frameData.buffer !== memory || frameData.byteOffset !== pointer)
            frameData = new Uint8Array(memory, pointer, engine.web_gpu_size());
        gl.useProgram(shaderProgram);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, texture);
        gl.activeTexture(gl.TEXTURE5);
        gl.bindTexture(gl.TEXTURE_2D, roomTexture);
        gl.bindBuffer(gl.UNIFORM_BUFFER, uniforms);
        gl.bufferSubData(gl.UNIFORM_BUFFER, 0, frameData);
        gl.drawArrays(gl.TRIANGLES, 0, vertices);
    }


    function initializeContext() {
        gl = canvas.getContext("webgl2", {
            alpha: false, antialias: false, depth: false, stencil: false,
            failIfMajorPerformanceCaveat: true,
        });
        if (!gl || gl.isContextLost()) throw new Error("Hardware WebGL 2 unavailable");
        gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
        gl.disable(gl.DITHER);
    }

    function initializeResolve(engine) {
        resolveProgram = createProgram(vertexSource, shaders[1]);
        resolveBuffer = uniformBuffer(resolveProgram, "Resolve", engine.web_gpu_resolve_size(), 1);
        gl.useProgram(resolveProgram);
        sourceUniform = gl.getUniformLocation(resolveProgram, "cpuSource");
        ["source", "depth", "history", "oldDepth"].forEach((name, unit) => {
            gl.uniform1i(gl.getUniformLocation(resolveProgram, name), unit);
        });
    }

    function initializeScene(engine) {
        program = createProgram(vertexSource, shaders[0]);
        uniforms = uniformBuffer(program, "Frame", engine.web_gpu_size(), 0);
        gl.activeTexture(gl.TEXTURE0);
        texture = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, texture);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
        engine.web_gpu_frame();
        const texels = new Float32Array(engine.memory.buffer, engine.web_gpu_texture(), 128 * 128);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.R32F, 128, 128, 0, gl.RED, gl.FLOAT, texels);
        gl.activeTexture(gl.TEXTURE5);
        roomTexture = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, roomTexture);
        gl.texStorage2D(gl.TEXTURE_2D, 10, gl.SRGB8_ALPHA8, 512, 512);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        let offset = engine.web_room_concrete();
        for (let level = 0, size = 512; level < 10; ++level, size >>= 1) {
            const count = size * size * 4;
            const data = new Uint8Array(engine.memory.buffer, offset, count);
            gl.texSubImage2D(gl.TEXTURE_2D, level, 0, 0, size, size, gl.RGBA, gl.UNSIGNED_BYTE, data);
            offset += count;
        }
        gl.useProgram(program);
        gl.uniform1i(gl.getUniformLocation(program, "concrete"), 0);
        gl.uniform1i(gl.getUniformLocation(program, "roomConcrete"), 5);
    }

    function initializeTiledProgram(engine, temporal) {
        const index = Number(temporal);
        tiledPrograms[index] = null;
        const defines = "#version 300 es\n#define PRIMARY_TILES" + (temporal ? "\n#define TEMPORAL_METADATA" : "");
        const fragment = shaders[0].replace("#version 300 es", defines);
        let tiled;
        try {
            tiled = createProgram(vertexSource, fragment);
            const block = gl.getUniformBlockIndex(tiled, "Frame");
            if (gl.getActiveUniformBlockParameter(tiled, block, gl.UNIFORM_BLOCK_DATA_SIZE) !== engine.web_gpu_size())
                throw new Error("Tiled GPU uniform layout mismatch");
            gl.uniformBlockBinding(tiled, block, 0);
            gl.useProgram(tiled);
            gl.uniform1i(gl.getUniformLocation(tiled, "concrete"), 0);
            gl.uniform1i(gl.getUniformLocation(tiled, "roomConcrete"), 5);
            gl.uniform1i(gl.getUniformLocation(tiled, "primaryTiles"), 1);
            if (!primaryTiles) {
                gl.activeTexture(gl.TEXTURE1);
                primaryTiles = gl.createTexture();
                gl.bindTexture(gl.TEXTURE_2D, primaryTiles);
                gl.texStorage2D(gl.TEXTURE_2D, 1, gl.R16UI, 40, 23);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
                if (gl.getError() !== gl.NO_ERROR) {
                    gl.deleteTexture(primaryTiles);
                    primaryTiles = null;
                    throw new Error("GPU tile texture unavailable");
                }
            }
            tiledPrograms[index] = tiled;
        } catch (error) {
            gl.deleteProgram(tiled || null);
            console.warn("Tiled GPU fallback:", error.message);
        }
    }

    function drawWorld(engine, pointer, width, height, temporal) {
        const index = Number(temporal);
        const tiles = !compatibility?.checked && tiledPrograms[index] !== null ? engine.web_gpu_primary_tiles?.() : 0;
        if (tiles && tiledPrograms[index] === undefined) initializeTiledProgram(engine, temporal);
        const tiled = tiledPrograms[index];
        if (!tiles || !tiled) {
            drawScene(engine, pointer, program, 3);
            return false;
        }
        const columns = Math.ceil(width / 32), rows = Math.ceil(height / 32);
        gl.activeTexture(gl.TEXTURE1);
        gl.bindTexture(gl.TEXTURE_2D, primaryTiles);
        uploadPrimaryTiles(new Uint16Array(engine.memory.buffer, tiles, columns * rows), columns, rows);
        drawScene(engine, pointer, tiled, 3);
        return true;
    }

    function uploadPrimaryTiles(masks, columns, rows) {
        if (uploadedTiles?.columns === columns && uploadedTiles.rows === rows) {
            let i = 0;
            while (i < masks.length && masks[i] === uploadedTiles.masks[i]) i++;
            if (i === masks.length) return;
        } else {
            uploadedTiles = { columns, rows, masks: new Uint16Array(masks.length) };
        }
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, columns, rows, gl.RED_INTEGER, gl.UNSIGNED_SHORT, masks);
        uploadedTiles.masks.set(masks);
    }

    window.forthGpu = {
        enable() {
            if (setting.checked) return;
            setting.checked = true;
            setting.dispatchEvent(new Event("change"));
        },
        get height() { return canvas.hidden ? 0 : inputHeight; },
        get backend() { return backend; },
        get cpuMs() { return cpuMs; },
        draw(engine, width, height, mode, milliseconds) {
            const cpu = !setting.checked;
            if ((cpu && (!mode || !engine.web_cpu_scaled_frame)) || failed || (!shaders && !loadError)) {
                if (targets && !failed) releaseTargets();
                backend = "CPU";
                showGpu(false);
                return false;
            }
            try {
                if (loadError) throw loadError;
                if (!gl) initializeContext();
                if (gl.isContextLost()) throw new Error("WebGL context lost");
                if (canvas.width !== width) canvas.width = width;
                if (canvas.height !== height) canvas.height = height;
                let native = false;
                if (mode) {
                    if (!resolveProgram) initializeResolve(engine);
                    if (!cpu && !program) initializeScene(engine);
                    if (!scaledFrame(engine, width, height, milliseconds, cpu)) throw new Error("Upscaler allocation failed");
                } else {
                    if (!program) initializeScene(engine);
                    releaseTargets();
                    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
                    gl.viewport(0, 0, width, height);
                    const pointer = engine.web_gpu_frame();
                    if (width === 1280 && height === 720) native = drawWorld(engine, pointer, width, height, false);
                    else drawScene(engine, pointer, program, 3);
                    inputHeight = height;
                    cpuMs = 0;
                }
                backend = cpu ? "CPU + WebGL" : native ? "GPU Native" : "GPU";
                if (canvas.hidden) showGpu(true);
                return true;
            } catch (error) {
                fallback(error);
                return false;
            }
        },
    };
    setting.addEventListener("change", () => {
        failed = false;
        if (game && !active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
    });
    compatibility?.addEventListener("change", () => {
        if (game && !active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
    });
    canvas.addEventListener("click", play);
    canvas.addEventListener("webglcontextlost", event => {
        event.preventDefault();
        fallback();
        if (game && !active && (!window.forthMenu || window.forthMenu.inGame())) draw(0);
    });
    canvas.addEventListener("webglcontextrestored", () => { gl = null; targets = null; failed = false; });
})();

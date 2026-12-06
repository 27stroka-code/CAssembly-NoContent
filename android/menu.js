(() => {
    const get = id => document.getElementById(id);
    const launcher = get("launcher");
    const home = launcher.querySelector(".menu-root");
    const continueButton = get("menu-continue");
    const gpu = get("gpu-setting");
    const compatibility = get("gpu-compatibility");
    const settings = [ui.quality, ui.gi, ui.mirror, ui.third, gpu, compatibility];
    const slotIds = [1, 2, 3];
    let modName = "", slot = null, selected = 1, ready = false;
    let currentWindow = home, opener = null;
    const slots = new Map();
    const prefix = "cassembly.android.";

    document.body.classList.add("launcher-open");
    get("menu-options").append(document.querySelector(".controls"));
    get("mod-picker").append(ui.mod, ui.file);
    const quality = ui.quality.closest("label");
    quality.parentElement.prepend(quality);

    // Ten-pixel source icons, displayed at exactly 2×.
    const icons = {
        play: ["#","###","#####","#######","#########","#######","#####","###","#"],
        sessions: ["####","##########","##      ##","##      ##","##      ##","##      ##","##########"],
        mods: ["  ######"," #######","###  ####","##    ###","###  ####"," #######","  ######"],
        settings: ["    ##"," #  ##  #","  ######","##########","###    ###","###    ###","##########","  ######"," #  ##  #","    ##"],
        exit: ["#######","##   ##","## # ##","##  ####","##  #####","##  ####","##   ##","#######"]
    };
    for (const button of home.querySelectorAll("[data-icon]")) {
        const canvas = document.createElement("canvas");
        canvas.width = canvas.height = 10;
        canvas.setAttribute("aria-hidden", "true");
        const art = canvas.getContext("2d");
        art.fillStyle = "#a7adaf";
        const rows = icons[button.dataset.icon];
        rows.forEach((line, y) => [...line].forEach((pixel, x) => {
            if (pixel === "#") art.fillRect(x, y + Math.floor((10 - rows.length) / 2), 1, 1);
        }));
        button.prepend(canvas);
    }

    function notice(id, message) {
        const output = get(id);
        output.textContent = message;
        output.hidden = !message;
    }

    function read(key) {
        try { return JSON.parse(localStorage.getItem(prefix + key)); }
        catch { return null; }
    }

    function write(key, data) {
        try {
            localStorage.setItem(prefix + key, JSON.stringify(data));
        } catch {
            notice("menu-error", "Память недоступна. Изменения сохранятся до закрытия игры.");
        }
    }

    function rememberSettings() {
        write("settings", {
            quality: ui.quality.value, gi: ui.gi.checked, mirror: ui.mirror.checked,
            third: ui.third.checked, gpu: gpu.checked, compatibleGpu: compatibility.checked
        });
    }

    function updateSettings() {
        const saved = read("settings");
        if (saved && [...ui.quality.options].some(option => option.value === saved.quality)) {
            ui.quality.value = saved.quality;
            for (const [input, name] of [[ui.gi, "gi"], [ui.mirror, "mirror"], [ui.third, "third"],
                                         [gpu, "gpu"], [compatibility, "compatibleGpu"]]) {
                if (typeof saved[name] === "boolean") input.checked = saved[name];
            }
        }
        setFeatures();
        setQuality();
    }

    function save() {
        if (slot === null) return;
        const start = game.web_save_state();
        const bytes = new Uint8Array(game.memory.buffer, start, game.web_state_size());
        let binary = "";
        for (let i = 0; i < bytes.length; i += 8192)
            binary += String.fromCharCode(...bytes.subarray(i, i + 8192));
        const data = { version: 3, modName, state: btoa(binary) };
        slots.set(slot, data);
        write("session." + slot, data);
        write("last", slot);
    }

    function restore(data) {
        if (!data || data.version !== 3 || typeof data.state !== "string") return false;
        const size = game.web_state_size();
        if (data.state.length !== Math.ceil(size / 3) * 4) return false;
        let bytes;
        try { bytes = atob(data.state); } catch { return false; }
        if (bytes.length !== size) return false;
        const start = game.web_save_state();
        new Uint8Array(game.memory.buffer, start, size).set(Uint8Array.from(bytes, c => c.charCodeAt(0)));
        if (!game.web_load_state()) return false;
        modName = typeof data.modName === "string" ? data.modName : "";
        ui.status.textContent = modName;
        return true;
    }

    function selectSlot(id) {
        if (slot === id) return true;
        const data = slots.get(id);
        if (data) {
            if (!restore(data)) {
                notice("menu-error", "Не удалось открыть сессию " + id + ".");
                showWindow(home);
                return false;
            }
        } else {
            game.web_reset();
            modName = "";
            ui.status.textContent = "First Room";
        }
        slot = id;
        setFeatures();
        return true;
    }

    function start(id) {
        if (!ready || !selectSlot(id)) return;
        notice("menu-error", "");
        launcher.hidden = true;
        document.body.classList.remove("launcher-open");
        save();
        play();
    }

    function openMenu() {
        if (!launcher.hidden) return;
        pause();
        save();
        launcher.hidden = false;
        document.body.classList.add("launcher-open");
        showWindow(home);
        continueButton.focus({ preventScroll: true });
    }

    function showWindow(panel) {
        currentWindow.hidden = true;
        currentWindow = panel;
        panel.hidden = false;
        if (panel !== home) panel.querySelector("[data-close]").focus({ preventScroll: true });
        else if (opener) opener.focus({ preventScroll: true });
        if (panel === home) opener = null;
    }

    function showSessions() {
        const list = get("session-list");
        list.textContent = "";
        get("session-start").disabled = !ready;
        for (const id of slotIds) {
            const button = document.createElement("button");
            const data = slots.get(id);
            button.textContent = data
                ? "Сессия " + id + " · " + (data.modName || "First Room")
                : "Новая сессия " + id;
            button.disabled = !ready;
            button.setAttribute("aria-pressed", id === selected);
            button.addEventListener("click", () => {
                selected = id;
                for (const entry of list.children) entry.setAttribute("aria-pressed", entry === button);
            });
            list.appendChild(button);
        }
    }

    function showMod() {
        get("mod-current").textContent = "Текущая сцена · " + (modName || "First Room");
    }

    for (const input of settings) input.addEventListener("change", rememberSettings);
    for (const button of home.querySelectorAll("[data-window]")) {
        button.addEventListener("click", () => {
            opener = button;
            if (button.dataset.window === "sessions") {
                selected = slot || slotIds.find(id => !slots.has(id)) || 1;
                showSessions();
            }
            if (button.dataset.window === "mods") showMod();
            showWindow(get("menu-" + button.dataset.window));
        });
    }
    for (const button of launcher.querySelectorAll("[data-close]")) {
        button.addEventListener("click", () => showWindow(home));
    }
    continueButton.addEventListener("click", () => start(slot || slotIds.find(id => !slots.has(id)) || 1));
    get("session-start").addEventListener("click", () => start(selected));
    get("mobile-settings").addEventListener("click", openMenu);
    get("menu-exit").addEventListener("click", () => location.assign("https://cassembly.invalid/exit"));
    document.addEventListener("visibilitychange", () => { if (document.hidden) openMenu(); });

    window.forthMenu = {
        ready() {
            for (const id of slotIds) {
                const data = read("session." + id);
                if (data) slots.set(id, data);
            }
            const last = read("last");
            notice("menu-error", "");
            if (slots.has(last)) selectSlot(last);
            updateSettings();
            ready = true;
            continueButton.disabled = false;
            if (currentWindow.id === "menu-sessions") showSessions();
        },
        failed(message) {
            showWindow(home);
            notice("menu-error", "Не удалось загрузить игру: " + message);
        },
        inGame() { return launcher.hidden; },
        gameFailed(message) {
            openMenu();
            notice("menu-error", "Не удалось начать игру: " + message);
        },
        modResult(name, error) {
            notice("mod-feedback", error || "Мод загружен.");
            if (!name) return;
            modName = name;
            if (!slot) slot = slotIds.find(id => !slots.has(id)) || 1;
            rememberSettings();
            save();
            showMod();
        },
        suspend: openMenu,
        back() {
            if (launcher.hidden) openMenu();
            else if (currentWindow !== home) showWindow(home);
            else return false;
            return true;
        }
    };
})();

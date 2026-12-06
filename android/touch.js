(function () {
    "use strict";

    const touch = {
        move: { x: 0, y: 0 },
        look: { x: 0, y: 0 },
        jump: false,
        sprint: false,
        crouch: false,
        buttons() {
            return (this.jump ? 1 : 0) | (this.sprint ? 2 : 0) | (this.crouch ? 4 : 0);
        },
        clear: null,
    };
    const pick = id => document.getElementById(id);
    const resetters = [];

    function bindStick(element, direction) {
        const thumb = element.firstElementChild;
        let pointer = null;
        function set(event) {
            const box = element.getBoundingClientRect();
            const radius = Math.min(box.width, box.height) * 0.33;
            const x = (event.clientX - (box.left + box.width / 2)) / radius;
            const y = (event.clientY - (box.top + box.height / 2)) / radius;
            const distance = Math.hypot(x, y);
            const input = Math.max(0, Math.min(1, (distance - .12) / .88));
            direction.x = distance > 0 ? x / distance * input : 0;
            direction.y = distance > 0 ? y / distance * input : 0;
            thumb.style.transform = "translate(" + (direction.x * radius) + "px," +
                (direction.y * radius) + "px)";
        }
        function reset() {
            const old = pointer;
            pointer = null;
            if (old !== null && element.hasPointerCapture(old)) element.releasePointerCapture(old);
            direction.x = direction.y = 0;
            thumb.style.transform = "";
        }
        element.addEventListener("pointerdown", event => {
            if (!active || pointer !== null) return;
            pointer = event.pointerId;
            element.setPointerCapture(pointer);
            set(event);
            event.preventDefault();
        });
        element.addEventListener("pointermove", event => {
            if (pointer !== null && event.pointerId === pointer) set(event);
        });
        for (const name of ["pointerup", "pointercancel", "lostpointercapture"]) {
            element.addEventListener(name, event => {
                if (pointer !== null && event.pointerId === pointer) reset();
            });
        }
        resetters.push(reset);
    }

    bindStick(pick("move-stick"), touch.move);
    bindStick(pick("look-stick"), touch.look);
    function showToggles() {
        for (const name of ["sprint", "crouch"]) pick("touch-" + name).setAttribute("aria-pressed", touch[name]);
    }
    touch.clear = () => {
        for (const reset of resetters) reset();
        touch.jump = touch.sprint = touch.crouch = false;
        showToggles();
    };
    window.forthTouch = touch;
    for (const name of ["sprint", "crouch"]) {
        pick("touch-" + name).addEventListener("click", () => {
            if (!active) return;
            touch[name] = !touch[name];
            if (touch[name]) touch[name === "sprint" ? "crouch" : "sprint"] = false;
            showToggles();
        });
    }
    pick("touch-jump").addEventListener("click", () => { if (active) touch.jump = true; });
    pick("touch-push").addEventListener("click", () => { if (active) game.web_push(); });
})();


if (typeof Module !== "undefined") {
    // Emscripten 5's Memory64 getaddrinfo passes a null ai_canonname pointer to
    // BigInt(), although null WASM pointers must be written as 0n. Keep the
    // workaround local to this demo instead of patching the installed emsdk.
    const globalObject = (typeof globalThis !== "undefined") ? globalThis :
                         ((typeof window !== "undefined") ? window : self);
    if (typeof globalObject.BigInt === "function") {
        const NativeBigInt = globalObject.BigInt;
        const Memory64BigInt = function(value) {
            return value === null ? NativeBigInt(0) : NativeBigInt(value);
        };
        Memory64BigInt.asIntN = NativeBigInt.asIntN;
        Memory64BigInt.asUintN = NativeBigInt.asUintN;
        globalObject.BigInt = Memory64BigInt;
    }

    if (typeof window !== "undefined" && typeof document !== "undefined") {
        window.osgVerseDemoReady = false;
        window.osgVerseFrames = 0;
        document.title = "osgVerse Earth + OSGB (WASM)";

        const controls = document.createElement("div");
        controls.className = "emscripten";
        controls.style.cssText = "margin:8px auto;display:flex;gap:8px;justify-content:center;align-items:center;flex-wrap:wrap";

        const label = document.createElement("span");
        label.id = "verse-demo-status";
        label.textContent = "Resolving NASA GIBS WMTS and loading OSGB tiles...";

        controls.appendChild(label);
        const spinner = document.getElementById("spinner");
        if (spinner && spinner.parentNode) spinner.parentNode.insertBefore(controls, spinner);

        window.osgVerseSetStatus = function(text) {
            label.textContent = text;
        };
    }
}

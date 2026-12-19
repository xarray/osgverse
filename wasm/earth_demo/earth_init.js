if (typeof Module !== "undefined") {
    // Emscripten 5's Memory64 getaddrinfo passes a null ai_canonname pointer to
    // BigInt(), although null WASM pointers must be written as 0n. Keep the
    // workaround local to this demo instead of patching the installed emsdk.
    if (typeof window.BigInt === "function") {
        const NativeBigInt = window.BigInt;
        const Memory64BigInt = function(value) {
            return value === null ? NativeBigInt(0) : NativeBigInt(value);
        };
        Memory64BigInt.asIntN = NativeBigInt.asIntN;
        Memory64BigInt.asUintN = NativeBigInt.asUintN;
        window.BigInt = Memory64BigInt;
    }

    const params = new URLSearchParams(window.location.search);
    const mode = params.get("mode") === "osgb" ? "osgb" : "ogc";
    window.osgVerseDemoMode = mode;
    window.osgVerseDemoReady = false;
    window.osgVerseFrames = 0;

    Module.preRun = Module.preRun || [];
    Module.preRun.push(function() {
        Module.arguments.push("--mode", mode);
    });

    document.title = mode === "osgb"
        ? "osgVerse OSGB Oblique Photography (WASM)"
        : "osgVerse OGC Earth (WASM)";

    const controls = document.createElement("div");
    controls.className = "emscripten";
    controls.style.cssText = "margin:8px auto;display:flex;gap:8px;justify-content:center;align-items:center;flex-wrap:wrap";

    const ogcLink = document.createElement("a");
    ogcLink.href = window.location.pathname;
    ogcLink.textContent = "OGC globe";
    const osgbLink = document.createElement("a");
    osgbLink.href = window.location.pathname + "?mode=osgb";
    osgbLink.textContent = "OSGB oblique scene";
    const label = document.createElement("span");
    label.id = "verse-demo-status";
    label.textContent = mode === "osgb" ? "Loading local OSGB data..." : "Resolving NASA GIBS WMTS...";

    controls.appendChild(ogcLink);
    controls.appendChild(osgbLink);
    controls.appendChild(label);
    const spinner = document.getElementById("spinner");
    if (spinner && spinner.parentNode) spinner.parentNode.insertBefore(controls, spinner);

    window.osgVerseSetStatus = function(text) {
        label.textContent = text;
    };
}

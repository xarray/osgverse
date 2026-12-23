if (typeof Module !== "undefined") {
    // The post-js runs in pthread workers too, where DOM objects do not exist.
    if (typeof window !== "undefined" && typeof document !== "undefined") {
        document.title = "osgVerse Gaussian Splatting (WASM, TEX2D)";
        window.osgVerseLoadedMessage = "";

        // WebGL1 needs these extensions before the first float texture upload.
        const canvas = document.getElementById("canvas");
        const preGl = canvas ? (canvas.getContext("webgl") || canvas.getContext("experimental-webgl")) : null;
        if (preGl) {
            preGl.getExtension("OES_texture_float");
            preGl.getExtension("OES_texture_half_float");
            preGl.getExtension("OES_texture_float_linear");
        }

        const controls = document.createElement("div");
        controls.className = "emscripten";
        controls.style.cssText = "margin:8px auto;display:flex;gap:10px;justify-content:center;align-items:center";
        const label = document.createElement("span");
        label.id = "verse-demo-status";
        label.textContent = "Loading parrot splat model...";
        controls.appendChild(label);

        const spinner = document.getElementById("spinner");
        if (spinner && spinner.parentNode) spinner.parentNode.insertBefore(controls, spinner);

        window.osgVerseSetStatus = function(text) {
            window.osgVerseLoadedMessage = text;
            label.textContent = text;
            const status = document.getElementById("status");
            if (status) status.textContent = text;
        };
    }
}

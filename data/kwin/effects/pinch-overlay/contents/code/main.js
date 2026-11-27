"use strict";

const pinchAppId = "io.github.ufna.pinch";

effects.windowAdded.connect(window => {
    if (window.fullScreen && window.windowClass.split(" ").includes(pinchAppId)) {
        // Cancel the opening animation even if another effect got the windowAdded signal first.
        effect.grab(window, Effect.WindowAddedGrabRole, true);
    }
});

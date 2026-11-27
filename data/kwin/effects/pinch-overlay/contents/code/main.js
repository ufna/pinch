"use strict";

const pinchAppId = "io.github.ufna.pinch";

function skipAnimation(window, grabRole) {
    if (window.fullScreen && window.windowClass.split(" ").includes(pinchAppId)) {
        // Cancel the animation even if another effect handled the signal first.
        effect.grab(window, grabRole, true);
    }
}

effects.windowAdded.connect(window => skipAnimation(window, Effect.WindowAddedGrabRole));
effects.windowClosed.connect(window => skipAnimation(window, Effect.WindowClosedGrabRole));

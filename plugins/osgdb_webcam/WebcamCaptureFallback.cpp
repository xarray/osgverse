#include "WebcamCapture.h"

namespace osgVerse
{
    // Platforms without a capture backend (e.g. macOS) get a no-op factory:
    // WebcamDevice handles the NULL return value and reports an error state
    WebcamCapture* WebcamCapture::create()
    {
        return NULL;
    }
}

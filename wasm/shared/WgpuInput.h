#ifndef MANA_WASM_SHARED_WGPUINPUT_HPP
#define MANA_WASM_SHARED_WGPUINPUT_HPP

#include <emscripten/html5.h>
#include <osgGA/GUIEventAdapter>
#include <osgViewer/Viewer>
#include <cstring>

namespace wasm_demo
{
    // osgVerse's SDL window feeds mouse events through SDL; the WebGPU canvas has
    // no SDL, so the page's DOM events are translated here.
    struct WgpuInputState
    {
        osgViewer::Viewer* viewer = NULL;
        int width = 800;
        int height = 600;
    };

    inline WgpuInputState& wgpuInputState()
    {
        static WgpuInputState state;
        return state;
    }

    inline void wgpuInputSendMouse(osgGA::GUIEventAdapter::EventType type, float x, float y,
                                   unsigned int mask)
    {
        WgpuInputState& state = wgpuInputState();
        if (!state.viewer) return;
        osgGA::GUIEventAdapter* ea = new osgGA::GUIEventAdapter;
        ea->setEventType(type);
        ea->setX(x); ea->setY(y);
        ea->setXmin(0.0f); ea->setXmax(float(state.width));
        ea->setYmin(0.0f); ea->setYmax(float(state.height));
        // y is already a bottom-left origin coordinate, so the adapter has to be
        // told that: with the default Y_INCREASING_DOWNWARDS, getYnormalized()
        // negates it a second time and a drag moves the camera the wrong way.
        ea->setMouseYOrientation(osgGA::GUIEventAdapter::Y_INCREASING_UPWARDS);
        ea->setButtonMask(mask);
        state.viewer->getEventQueue()->addEvent(ea);
    }

    inline void wgpuInputSendWheel(osgGA::GUIEventAdapter::ScrollingMotion motion, float x, float y)
    {
        WgpuInputState& state = wgpuInputState();
        if (!state.viewer) return;
        osgGA::GUIEventAdapter* ea = new osgGA::GUIEventAdapter;
        ea->setEventType(osgGA::GUIEventAdapter::SCROLL);
        ea->setScrollingMotion(motion);
        ea->setX(x); ea->setY(y);
        ea->setXmin(0.0f); ea->setXmax(float(state.width));
        ea->setYmin(0.0f); ea->setYmax(float(state.height));
        ea->setMouseYOrientation(osgGA::GUIEventAdapter::Y_INCREASING_UPWARDS);
        state.viewer->getEventQueue()->addEvent(ea);
    }

    inline void wgpuInputSendKey(int key)
    {
        WgpuInputState& state = wgpuInputState();
        if (!state.viewer) return;
        osgGA::GUIEventAdapter* ea = new osgGA::GUIEventAdapter;
        ea->setEventType(osgGA::GUIEventAdapter::KEYDOWN);
        ea->setKey(key);
        state.viewer->getEventQueue()->addEvent(ea);
    }

    inline EM_BOOL wgpuOnMouse(int eventType, const EmscriptenMouseEvent* e, void*)
    {
        WgpuInputState& state = wgpuInputState();
        const bool isDown = eventType == EMSCRIPTEN_EVENT_MOUSEDOWN;
        const bool isUp = eventType == EMSCRIPTEN_EVENT_MOUSEUP;
        // Emscripten stopped filling canvasX/canvasY, so targetX/targetY (relative
        // to the canvas, top-left origin) are used and y is flipped for OSG.
        const float x = float(e->targetX);
        const float y = float(state.height - e->targetY);

        unsigned int mask = 0;
        if (e->buttons & 1) mask |= osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON;
        if (e->buttons & 4) mask |= osgGA::GUIEventAdapter::MIDDLE_MOUSE_BUTTON;
        if (e->buttons & 2) mask |= osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON;

        if (isDown) wgpuInputSendMouse(osgGA::GUIEventAdapter::PUSH, x, y, mask);
        else if (isUp) wgpuInputSendMouse(osgGA::GUIEventAdapter::RELEASE, x, y, mask);
        else wgpuInputSendMouse(osgGA::GUIEventAdapter::DRAG, x, y, mask);
        return EM_TRUE;
    }

    inline EM_BOOL wgpuOnWheel(int, const EmscriptenWheelEvent* e, void*)
    {
        WgpuInputState& state = wgpuInputState();
        wgpuInputSendWheel(e->deltaY > 0 ? osgGA::GUIEventAdapter::SCROLL_UP
                                         : osgGA::GUIEventAdapter::SCROLL_DOWN,
                           float(e->mouse.targetX), float(state.height - e->mouse.targetY));
        return EM_TRUE;
    }

    inline EM_BOOL wgpuOnKeyDown(int, const EmscriptenKeyboardEvent* e, void*)
    {
        if (e->keyCode == 32 || std::strcmp(e->key, " ") == 0)
        {
            wgpuInputSendKey(osgGA::GUIEventAdapter::KEY_Space);
            return EM_TRUE;
        }
        return EM_FALSE;
    }

    /** Install the DOM mouse/wheel/key callbacks used by the WebGPU demos. */
    inline void installWgpuInput(osgViewer::Viewer* viewer, int width, int height)
    {
        WgpuInputState& state = wgpuInputState();
        state.viewer = viewer; state.width = width; state.height = height;

        // "#canvas" is the selector the WebGPU surface was created from; html5.h has
        // no EMSCRIPTEN_EVENT_TARGET_CANVAS, so the element is named directly.
        emscripten_set_mousedown_callback("#canvas", NULL, 1, wgpuOnMouse);
        emscripten_set_mouseup_callback("#canvas", NULL, 1, wgpuOnMouse);
        emscripten_set_mousemove_callback("#canvas", NULL, 1, wgpuOnMouse);
        emscripten_set_wheel_callback("#canvas", NULL, 1, wgpuOnWheel);
        emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, 1, wgpuOnKeyDown);
    }
}

#endif

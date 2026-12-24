#ifndef MANA_WASM_SHARED_DEMOCOMMON_HPP
#define MANA_WASM_SHARED_DEMOCOMMON_HPP

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif
#include <osg/Notify>
#include <osgGA/GUIEventAdapter>
#include <osgGA/GUIEventHandler>

namespace wasm_demo
{
    /** Report a loading status to the page and the browser console, or to the OSG
        notification handler on native platforms. Safe to call from the main thread in
        both the WebGL (SDL) and WebGPU (canvas) demos. */
    inline void reportSceneStatus(const char* tag, const char* message, bool loaded)
    {
#if defined(__EMSCRIPTEN__)
        EM_ASM({
            const tag = UTF8ToString($0);
            const message = UTF8ToString($1);
            if (typeof window !== 'undefined')
            {
                window.osgVerseSceneLoaded = $2 !== 0;
                window.osgVerseFrames = 0;
                window.osgVerseLoadedMessage = message;
                if (typeof window.osgVerseSetStatus === 'function')
                    window.osgVerseSetStatus(message);
            }
            if (typeof document !== 'undefined')
            {
                const status = document.getElementById('status');
                if (status) status.textContent = message;
                const label = document.getElementById('verse-demo-status');
                if (label) label.textContent = message;
            }
            console.log('[' + tag + '] ' + message);
        }, tag, message, loaded ? 1 : 0);
#else
        if (loaded)
        { OSG_NOTICE << "[" << tag << "] " << message << std::endl; }
        else
        { OSG_WARN << "[" << tag << "] " << message << std::endl; }
#endif
    }

    /** Count frames and expose readiness flags used by automated verification. */
    class DemoStatusHandler : public osgGA::GUIEventHandler
    {
    public:
        DemoStatusHandler() : _frames(0) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
            ++_frames;
            if (_frames == 1 || _frames == 5 || _frames == 30 || (_frames % 60) == 0)
            {
#if defined(__EMSCRIPTEN__)
                EM_ASM({
                    if (typeof window !== 'undefined')
                    {
                        window.osgVerseFrames = $0;
                        if ($0 >= 5)
                        {
                            window.osgVerseDemoReady = true;
                            if (window.osgVerseSceneLoaded &&
                                typeof window.osgVerseLoadedMessage === 'string')
                            {
                                if (typeof window.osgVerseSetStatus === 'function')
                                    window.osgVerseSetStatus(window.osgVerseLoadedMessage);
                                if (typeof document !== 'undefined')
                                {
                                    const status = document.getElementById('status');
                                    if (status) status.textContent = window.osgVerseLoadedMessage;
                                }
                            }
                        }
                    }
                }, _frames);
#else
                OSG_INFO << "[DemoStatus] frames: " << _frames << std::endl;
#endif
            }
            return false;
        }

    protected:
        int _frames;
    };
}

#endif

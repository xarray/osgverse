// NAPI bridge between the ArkTS XComponent and the osgVerse native renderer.
//
// The XComponent (type SURFACE, libraryname 'osgverse_ohos') hands its
// OHNativeWindow to native code through OH_NativeXComponent_Callback. Those
// callbacks forward the window handle, size changes, destruction and touch
// events to OsgVerseRenderer, which feeds GraphicsWindowOHOS.
#include <memory>
#include <string>

#include <napi/native_api.h>
#include <hilog/log.h>
#include <ace/xcomponent/native_interface_xcomponent.h>

#include <osgViewer/GraphicsWindow>   // USE_GRAPICSWINDOW_IMPLEMENTATION

#include "OsgVerseRenderer.h"
#include "AssetExtractor.h"

// Register the "OHOS" windowing system backed by GraphicsWindowOHOS.
USE_GRAPICSWINDOW_IMPLEMENTATION(OHOS)

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0x0A11
#define LOG_TAG "osgVerseNAPI"
#define LOGI(...) ((void)OH_LOG_Print(LOG_APP, LOG_INFO, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))
#define LOGW(...) ((void)OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, LOG_TAG, __VA_ARGS__))

namespace
{
    OH_NativeXComponent_Callback g_callbacks;

    napi_env g_env = NULL;

    int32_t getSurfaceSize(OH_NativeXComponent* component, void* window, int& w, int& h)
    {
        uint64_t w64 = 0, h64 = 0;
        int32_t ret = OH_NativeXComponent_GetXComponentSize(component, window, &w64, &h64);
        if (ret == OH_NATIVEXCOMPONENT_RESULT_SUCCESS)
        {
            w = static_cast<int>(w64);
            h = static_cast<int>(h64);
        }
        return ret;
    }

    void OnSurfaceCreated(OH_NativeXComponent* component, void* window)
    {
        int w = 0, h = 0;
        getSurfaceSize(component, window, w, h);
        if (w <= 0 || h <= 0) { w = 720; h = 1280; }
        LOGI("OnSurfaceCreated window=%p size=%dx%d", window, w, h);
        OsgVerseRenderer::instance()->setSurface(window, w, h);
    }

    void OnSurfaceChanged(OH_NativeXComponent* component, void* window)
    {
        int w = 0, h = 0;
        getSurfaceSize(component, window, w, h);
        LOGI("OnSurfaceChanged size=%dx%d", w, h);
        OsgVerseRenderer::instance()->setSurface(window, w, h);
    }

    void OnSurfaceDestroyed(OH_NativeXComponent*, void*)
    {
        LOGI("OnSurfaceDestroyed");
        OsgVerseRenderer::instance()->surfaceDestroyed();
    }

    void DispatchTouchEvent(OH_NativeXComponent* component, void* window)
    {
        OH_NativeXComponent_TouchEvent event;
        if (OH_NativeXComponent_GetTouchEvent(component, window, &event) !=
            OH_NATIVEXCOMPONENT_RESULT_SUCCESS || event.numPoints == 0)
            return;
        int action = static_cast<int>(event.type); // DOWN=0 UP=1 MOVE=2 CANCEL=3
        OsgVerseRenderer::instance()->onTouch(action, event.x, event.y);
    }

    void registerCallbacks(OH_NativeXComponent* component)
    {
        if (!component) return;
        g_callbacks.OnSurfaceCreated = OnSurfaceCreated;
        g_callbacks.OnSurfaceChanged = OnSurfaceChanged;
        g_callbacks.OnSurfaceDestroyed = OnSurfaceDestroyed;
        g_callbacks.DispatchTouchEvent = DispatchTouchEvent;
        int32_t ret = OH_NativeXComponent_RegisterCallback(component, &g_callbacks);
        LOGW("RegisterCallback component=%p ret=%d", component, ret);
    }

    /** NAPI: bindContext(context) - unwrap the XComponent context object passed
        by XComponent.onLoad (the context carries the native XComponent via
        napi_wrap when libraryname is used). */
    napi_value BindContext(napi_env env, napi_callback_info info)
    {
        size_t argc = 1;
        napi_value args[1] = { NULL };
        napi_get_cb_info(env, info, &argc, args, NULL, NULL);
        if (argc < 1 || args[0] == NULL) return NULL;

        OH_NativeXComponent* component = NULL;
        napi_status status = napi_unwrap(env, args[0], reinterpret_cast<void**>(&component));
        LOGW("bindContext unwrap status=%d component=%p", (int)status, component);
        if (status == napi_ok && component) registerCallbacks(component);
        return NULL;
    }

    /** NAPI: selectDemo(index)
        0 = PBR + Deferred, 1 = Earth + OSGB, 2 = Gaussian Splatting. */
    napi_value SelectDemo(napi_env env, napi_callback_info info)
    {
        size_t argc = 1;
        napi_value args[1] = { NULL };
        napi_get_cb_info(env, info, &argc, args, NULL, NULL);
        if (argc < 1 || args[0] == NULL) return NULL;

        int32_t index = 0;
        if (napi_get_value_int32(env, args[0], &index) != napi_ok)
        {
            LOGW("selectDemo expects an integer index");
            return NULL;
        }
        OsgVerseRenderer::instance()->selectDemo(index);
        return NULL;
    }

    /** NAPI: prepareAssets(resourceManager, filesDir)
        Extracts the demo resources from the HAP rawfile into <filesDir>/assets
        and hands the directory to OsgVerseRenderer before rendering starts. */
    napi_value PrepareAssets(napi_env env, napi_callback_info info)
    {
        size_t argc = 2;
        napi_value args[2] = { NULL, NULL };
        napi_get_cb_info(env, info, &argc, args, NULL, NULL);
        if (argc < 2 || args[0] == NULL || args[1] == NULL)
        {
            LOGW("prepareAssets needs (resourceManager, filesDir)");
            return NULL;
        }

        size_t len = 0;
        napi_get_value_string_utf8(env, args[1], NULL, 0, &len);
        std::string filesDir(len, '\0');
        if (len > 0)
            napi_get_value_string_utf8(env, args[1], &filesDir[0], len + 1, &len);

        std::string assetDir = AssetExtractor::extract(env, args[0], filesDir);
        LOGI("prepareAssets assetDir=%{public}s", assetDir.c_str());
        OsgVerseRenderer::instance()->setAssetDir(assetDir);
        return NULL;
    }

    napi_value Init(napi_env env, napi_value exports)
    {
        g_env = env;
        napi_property_descriptor desc[] = {
            { "bindContext", NULL, BindContext, NULL, NULL, NULL, napi_default_method, NULL },
            { "prepareAssets", NULL, PrepareAssets, NULL, NULL, NULL, napi_default_method, NULL },
            { "selectDemo", NULL, SelectDemo, NULL, NULL, NULL, napi_default_method, NULL },
        };
        napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);

        // Some SDK versions expose the native XComponent on the exports object
        // instead of (or in addition to) the onLoad context. Support that path.
        napi_value xcomponentObj = NULL;
        if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &xcomponentObj) ==
                napi_ok && xcomponentObj != NULL)
        {
            OH_NativeXComponent* component = NULL;
            if (napi_unwrap(env, xcomponentObj, reinterpret_cast<void**>(&component)) == napi_ok)
                registerCallbacks(component);
        }

        LOGI("NAPI module initialized");
        return exports;
    }
}

extern "C" __attribute__((constructor)) void RegisterOsgVerseModule(void)
{
    napi_module module = {
        1,                       // nm_version
        0,                       // nm_flags
        NULL,                    // nm_filename
        Init,                    // nm_register_func
        "osgverse_ohos",         // nm_modname (must match XComponent libraryname)
        NULL,                    // nm_priv
        { 0 }                    // reserved
    };
    napi_module_register(&module);
}

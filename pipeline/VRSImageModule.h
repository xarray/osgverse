#ifndef MANA_PP_VRSIMAGE_MODULE_HPP
#define MANA_PP_VRSIMAGE_MODULE_HPP

#include <osg/Image>
#include <osg/Camera>
#include <osg/State>
#include <osg/RenderInfo>
#include <map>
#include <string>
#include <vector>
#include "Pipeline.h"

#ifndef GL_R8UI
    #define GL_R8UI                                0x8D30
#endif
#ifndef GL_RED_INTEGER
    #define GL_RED_INTEGER                         0x8D94
#endif

#ifndef GL_SHADING_RATE_IMAGE_BINDING_NV
    #define GL_SHADING_RATE_IMAGE_BINDING_NV       0x955B
    #define GL_SHADING_RATE_IMAGE_TEXEL_WIDTH_NV   0x955C
    #define GL_SHADING_RATE_IMAGE_TEXEL_HEIGHT_NV  0x955D
    #define GL_SHADING_RATE_IMAGE_PALETTE_SIZE_NV  0x955E
    #define GL_SHADING_RATE_IMAGE_NV               0x9563
    #define GL_SHADING_RATE_NO_INVOCATIONS_NV      0x9564
    #define GL_SHADING_RATE_1_INVOCATION_PER_PIXEL_NV      0x9565
    #define GL_SHADING_RATE_1_INVOCATION_PER_2X2_PIXELS_NV 0x9568
    #define GL_SHADING_RATE_1_INVOCATION_PER_4X4_PIXELS_NV 0x956B
#endif

namespace osgVerse
{
    /** Pipeline module for OpenGL Variable Rate Shading (GL_NV_shading_rate_image).
        The shading rate is entirely driven by a user-supplied R8UI image (one palette index
        per texel block, typically 16x16 pixels) and a palette installed per viewport. No
        shader changes are required: the image is bound and enabled around geometry passes
        (GBuffer / forward) with pre/post draw callbacks, and restored afterwards so that
        shadow, post-processing and UI passes keep full shading rate.

        Follows the LightModule / ShadowModule pattern (registered with Pipeline::addModule).
        On hardware without GL_NV_shading_rate_image (AMD/Intel/Mesa/GLES/WebGL) it logs a
        notice once and becomes a no-op. */
    class VRSImageModule : public RenderingModuleBase
    {
    public:
        VRSImageModule(const std::string& name, Pipeline* pipeline);
        virtual VRSImageModule* asVRSImageModule() { return this; }
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv);

        /** Runtime extension probe. Must be called with a current GL context. */
        bool isSupported(osg::State* state);
        bool isSupported() const { return _supported; }

        /** User-supplied rate image: GL_R8UI / GL_RED_INTEGER / GL_UNSIGNED_BYTE,
            sized ceil(stageWidth / texelWidth) x ceil(stageHeight / texelHeight). */
        bool setRateImage(osg::Image* image);
        osg::Image* getRateImage() { return _rateImage.get(); }
        const osg::Image* getRateImage() const { return _rateImage.get(); }
        void markRateImageDirty() { _imageDirty = true; }

        /** Load a rate image from a file: raw byte files (.r8/.raw) are read as palette
            indices directly; image formats (PNG/JPG/...) are decoded and their red channel
            is used as the palette index. */
        static osg::Image* loadRateImage(const std::string& file);

        /** Allocate a zero-filled R8UI rate image sized for 'fbWidth x fbHeight' */
        osg::Image* createRateImage(int fbWidth, int fbHeight) const;

        /** Fill a foveated rate image: center at full rate (1x1), falling off to 2x2,
            4x4 and no invocations towards the corners (see gl_vrs sample). */
        bool fillFoveationImage(osg::Image* image, float centerX = 0.5f, float centerY = 0.5f,
                                float innerRadius = 0.28f, float midRadius = 0.42f,
                                float outerRadius = 0.55f);

        /** Palette entries are indexed by the R8UI texel values. Default palette:
            0 = no invocations, 1 = 1x1, 2 = 1/2x2, 3 = 1/4x4, rest = 1x1. */
        bool setPalette(const std::vector<GLenum>& rates, unsigned int viewport = 0);
        void setDefaultPalette();
        bool setupPalette(osg::State* state, unsigned int viewport = 0);
        const std::vector<GLenum>& getPalette() const { return _palette; }

        void setEnabled(bool b) { _enabled = b; }
        bool getEnabled() const { return _enabled; }
        int getTexelWidth() const { return _texelWidth; }
        int getTexelHeight() const { return _texelHeight; }
        int getPaletteSize() const { return _paletteSize; }

        /** Attach pre/post draw callbacks to a stage camera, chaining existing callbacks. */
        bool attach(osg::Camera* camera);
        void detach(osg::Camera* camera);
        bool createStages(Pipeline::Stage* gbuffer, osg::Camera* forwardCam = NULL);

        /** Called from DrawCallback; application code normally does not need these. */
        void beginRate(osg::State* state, osg::Camera* camera = NULL);
        void endRate(osg::State* state);
        void releaseGLObjects(osg::State* state);

    protected:
        virtual ~VRSImageModule();

        struct SavedState { bool enabled; GLint binding; };
        class DrawCallback : public osg::Camera::DrawCallback
        {
        public:
            DrawCallback(VRSImageModule* module, bool preDraw,
                         osg::Camera::DrawCallback* subCallback = NULL)
                : _module(module), _preDraw(preDraw), _subCallback(subCallback) {}
            virtual void operator()(osg::RenderInfo& renderInfo) const;
            virtual void releaseGLObjects(osg::State* state = 0) const;
            osg::Camera::DrawCallback* getSubCallback() const { return _subCallback.get(); }

        protected:
            osg::observer_ptr<VRSImageModule> _module;
            bool _preDraw;
            osg::ref_ptr<osg::Camera::DrawCallback> _subCallback;
        };

        bool loadExtensions();
        bool uploadRateImage(osg::State* state);
        bool ensureAutoRateImage(osg::State* state, osg::Camera* camera = NULL);

        std::string _name;
        osg::observer_ptr<Pipeline> _pipeline;
        bool _supported, _enabled, _imageDirty, _autoImage;
        int _texelWidth, _texelHeight, _paletteSize;
        int _autoImageWidth, _autoImageHeight;
        std::vector<GLenum> _palette;
        osg::ref_ptr<osg::Image> _rateImage;
        std::map<unsigned int, GLuint> _rateTextures;
        std::map<unsigned int, std::pair<int, int> > _rateTextureSizes;
        std::map<unsigned int, SavedState> _savedStates;
        osg::ref_ptr<DrawCallback> _preCallback, _postCallback;
        std::vector<osg::observer_ptr<osg::Camera>> _attachedCameras;
    };
}

#endif

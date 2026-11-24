#include <osg/TextureRectangle>
#include <osg/Texture3D>
#include <osg/FrameBufferObject>
#include <osg/Texture2D>
#include "HistoryBufferCallback.h"
using namespace osgVerse;

HistoryBufferCallback::HistoryBufferCallback(unsigned int size)
: CameraDrawCallback(), _srcFboGl(0), _lastHistoryIndex(0) { setHistorySize(size); }

HistoryBufferCallback::~HistoryBufferCallback() {}

void HistoryBufferCallback::setup(Pipeline::Stage* stage, const std::string& buffer,
                                  DeferredRenderCallback* callback)
{
    if (!stage) return; _stage = stage; _bufferName = buffer;
    _deferredCallback = callback;
    CameraDrawCallback::setup(_stage->camera.get(), 2);  // as post draw callback
}

void HistoryBufferCallback::operator()(osg::RenderInfo& renderInfo) const
{
    unsigned int historySize = _historyTextures.size();
    if (_stage.valid() && _lastHistoryIndex < historySize)
    {
        osg::Texture* srcTexture = _stage->getBufferTexture(_bufferName);
        osg::Texture* dstTexture = _historyTextures[_lastHistoryIndex].get();
        std::map<unsigned int, std::pair<std::string, unsigned int>>::
            const_iterator it = _applyTextureMap.find(_lastHistoryIndex);
        if (srcTexture && !dstTexture)
        {
            dstTexture = const_cast<HistoryBufferCallback*>(this)->createTexture(
                srcTexture, _lastHistoryIndex, renderInfo.getContextID());
        }
        // The texture binding must follow the ping-pong index EVERY frame: applying it only
        // when the texture is first created leaves the stage reading one frozen texture (the
        // odd/even frames then accumulate along two desynchronized chains — one of them even
        // reads its own 2-frame-old output), which shows up as a static shimmer as soon as the
        // sub-pixel jitter makes consecutive frames differ
        if (dstTexture && it != _applyTextureMap.end())
            _stage->applyTexture(dstTexture, it->second.first, it->second.second);

        osg::State& state = *renderInfo.getState();
        osg::Viewport* viewport = renderInfo.getCurrentCamera()->getViewport();
        if (dstTexture && viewport)
        {   // Note: osg unbinds the FBO of the stage before calling this post-draw callback
            // (see RenderStage::draw()), while copyTexSubImage2D always reads from the
            // currently bound read framebuffer: without binding the stage's FBO explicitly,
            // wrong data (usually the default framebuffer) would be recorded as history.
            // The stage FBO is rebuilt here from the buffer texture itself rather than looked
            // up in the deferred callback's query map: that map is filled during culling and
            // gets overwritten whenever osg reuses an FBO object for another camera (which
            // happens as soon as deferred stages of the post chain exist), so the lookup
            // returns NULL or a foreign FBO and silently breaks the temporal accumulation
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
            osg::GLExtensions* ext = state.get<osg::GLExtensions>();
#else
            osg::FBOExtensions* ext = osg::FBOExtensions::instance(renderInfo.getContextID(), true);
#endif
            if (_srcFboGl == 0)
            {   // Build the read framebuffer manually: osg::FrameBufferObject::apply proved
                // unreliable here (the READ binding stayed 0 after it), and the query map of
                // the deferred callback can not be trusted either (see the comment above)
                GLuint texId = 0;
                auto texObj = srcTexture->getTextureObject(state.getContextID());
                if (texObj != NULL) texId = texObj->id();
                ext->glGenFramebuffers(1, &_srcFboGl);
                ext->glBindFramebuffer(0x8D40 /*GL_FRAMEBUFFER*/, _srcFboGl);
                ext->glFramebufferTexture2D(0x8D40, 0x8CE0 /*GL_COLOR_ATTACHMENT0*/,
                    GL_TEXTURE_2D, texId, 0);
                ext->glBindFramebuffer(0x8D40, 0);
            }
            ext->glBindFramebuffer(0x8CA8 /*GL_READ_FRAMEBUFFER*/, _srcFboGl);

            osg::Texture1D* texture1D = 0; osg::Texture2D* texture2D = 0;
            osg::TextureRectangle* textureRec = 0;
            if ((texture2D = dynamic_cast<osg::Texture2D*>(dstTexture)) != 0)
            {
                texture2D->copyTexSubImage2D(state,
                    static_cast<int>(viewport->x()), static_cast<int>(viewport->y()),
                    static_cast<int>(viewport->x()), static_cast<int>(viewport->y()),
                    static_cast<int>(viewport->width()), static_cast<int>(viewport->height()));
            }
            else if ((textureRec = dynamic_cast<osg::TextureRectangle*>(dstTexture)) != 0)
            {
                textureRec->copyTexSubImage2D(state,
                    static_cast<int>(viewport->x()), static_cast<int>(viewport->y()),
                    static_cast<int>(viewport->x()), static_cast<int>(viewport->y()),
                    static_cast<int>(viewport->width()), static_cast<int>(viewport->height()));
            }
            else if ((texture1D = dynamic_cast<osg::Texture1D*>(dstTexture)) != 0)
            {
                texture1D->copyTexSubImage1D(state,
                    static_cast<int>(viewport->x()), static_cast<int>(viewport->x()),
                    static_cast<int>(viewport->y()), static_cast<int>(viewport->width()));
            }

            // Restore the default framebuffer as the read buffer, so that this callback
            // doesn't change the FBO binding expected by the following draw calls
            {
                GLuint fboId = state.getGraphicsContext()
                             ? state.getGraphicsContext()->getDefaultFboId() : 0;
                ext->glBindFramebuffer(GL_READ_FRAMEBUFFER_EXT, fboId);
            }
        }
    }

    _lastHistoryIndex++;
    if (historySize <= _lastHistoryIndex) _lastHistoryIndex = 0;
}

void HistoryBufferCallback::applyStageTexture(const std::string& name, unsigned int unit, unsigned int index)
{ _applyTextureMap[index] = std::pair<std::string, unsigned int>(name, unit); }

std::string HistoryBufferCallback::getAppliedTextureData(unsigned int index, unsigned int& unit)
{
    if (_applyTextureMap.find(index) == _applyTextureMap.end()) return std::string();
    unit = _applyTextureMap[index].second; return _applyTextureMap[index].first;
}

osg::Texture* HistoryBufferCallback::createTexture(osg::Texture* src, unsigned int index,
                                                   unsigned int contextID)
{
    osg::Texture* target = static_cast<osg::Texture*>(src->clone(osg::CopyOp::SHALLOW_COPY));
    target->dirtyTextureParameters(); target->dirtyTextureObject();
    _historyTextures[index] = target; return target;
}

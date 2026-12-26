#if !defined(VERSE_EMBEDDED_GLES2) && !defined(VERSE_EMBEDDED_GLES3)
#   include "3rdparty/GL/glew.h"
#endif

#include <osg/io_utils>
#include <osg/Version>
#include <osg/GL>
#include <iostream>

#include <thrust/sort.h>
#include <thrust/device_vector.h>
#include <thrust/execution_policy.h>
#include <musa.h>
#include <musaGL.h>
#include <musa_runtime.h>

#define ONLY_CUDA_DEFINITIONS
#include "../Utilities.h"
using namespace osgVerse;

namespace
{
    __global__ void verseGLTextureToTensorKernel(const uchar4* src, int srcW, int srcH, void* dst, int channels,
                                                 int dstW, int dstH, int nhwc, int asBGR, int outputType,
                                                 int flipY, int useNorm,
                                                 float m0, float m1, float m2, float s0, float s1, float s2)
    {
        int x = blockIdx.x * blockDim.x + threadIdx.x;
        int y = blockIdx.y * blockDim.y + threadIdx.y;
        if (x >= dstW || y >= dstH) return;

        float fx = ((float)x + 0.5f) * (float)srcW / (float)dstW - 0.5f;
        int sy = flipY ? (dstH - 1 - y) : y;
        float fy = ((float)sy + 0.5f) * (float)srcH / (float)dstH - 0.5f;
        int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
        float tx = fx - (float)x0, ty = fy - (float)y0;
        float p[2][2][4];
        for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i)
        {
            int xx = x0 + i; int yy = y0 + j;
            xx = xx < 0 ? 0 : (xx >= srcW ? srcW - 1 : xx);
            yy = yy < 0 ? 0 : (yy >= srcH ? srcH - 1 : yy);
            uchar4 q = src[yy * srcW + xx];
            p[j][i][0] = (float)q.x; p[j][i][1] = (float)q.y;
            p[j][i][2] = (float)q.z; p[j][i][3] = (float)q.w;
        }

        float v[4];
        for (int ch = 0; ch < 4; ++ch)
        {
            float top = p[0][0][ch] * (1.0f - tx) + p[0][1][ch] * tx;
            float bottom = p[1][0][ch] * (1.0f - tx) + p[1][1][ch] * tx;
            v[ch] = top * (1.0f - ty) + bottom * ty;
        }

        float out[4];
        if (channels == 1) { out[0] = v[0]; }
        else if (channels == 2) { out[0] = v[0]; out[1] = v[3]; }
        else if (channels == 3)
        {
            if (asBGR) { out[0] = v[2]; out[1] = v[1]; out[2] = v[0]; }
            else { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; }
        }
        else
        {
            if (asBGR) { out[0] = v[2]; out[1] = v[1]; out[2] = v[0]; out[3] = v[3]; }
            else { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = v[3]; }
        }

        long long pixel = (long long)y * dstW + x;
        long long plane = (long long)dstW * dstH;
        float means[3] = { m0, m1, m2 }, stds[3] = { s0, s1, s2 };
        for (int ch = 0; ch < channels; ++ch)
        {
            long long idx = nhwc ? (pixel * channels + ch) : (ch * plane + pixel);
            float value = out[ch];
            if (outputType == 1)
            {
                value /= 255.0f;
                if (useNorm && ch < 3 && stds[ch] != 0.0f)
                    value = (value - means[ch]) / stds[ch];
                ((float*)dst)[idx] = value;
            }
            else
            {
                int iv = (int)(value + 0.5f);
                iv = iv < 0 ? 0 : (iv > 255 ? 255 : iv);
                ((unsigned char*)dst)[idx] = (unsigned char)iv;
            }
        }
    }
}

CUdeviceptr CudaAlgorithm::convertGLTextureToTensor(unsigned int textureId, int srcWidth, int srcHeight,
                                                    int channels, int dstWidth, int dstHeight,
                                                    bool nhwc, int outputType, bool asBGR, size_t* outBytes,
                                                    const float* mean, const float* std, bool flipY)
{
    if (outBytes) *outBytes = 0;
    if (textureId == 0 || srcWidth <= 0 || srcHeight <= 0 || channels < 1 || channels > 4
        || (outputType != 0 && outputType != 1))
    {
        OSG_WARN << "[CudaAlgorithm] Invalid GPU texture -> tensor parameters" << std::endl;
        return 0;
    }
    if (dstWidth <= 0) dstWidth = srcWidth;
    if (dstHeight <= 0) dstHeight = srcHeight;

    const size_t srcBytes = (size_t)srcWidth * (size_t)srcHeight * 4;
    const size_t elemSize = (outputType == 1) ? 4 : 1;
    const size_t dstBytes = (size_t)dstWidth * (size_t)dstHeight * (size_t)channels * elemSize;

    // MUSA-OpenGL interop: the pixels are read back into a GL PBO, which is then
    // mapped as a MUSA device pointer. Registering the texture as a MUSA image
    // array and copying it with muMemcpy2D crashes in the current MUSA driver,
    // while the PBO path is stable (it is also what TextureResource uses).
#if defined(VERSE_EMBEDDED_GLES2) || defined(VERSE_EMBEDDED_GLES3)
    OSG_WARN << "[CudaAlgorithm] GPU texture -> tensor is not supported on GLES builds" << std::endl;
    return 0;
#else
    GLint prevTexture = 0, prevPackBuffer = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPackBuffer);

    GLuint pbo = 0;
    glGenBuffers(1, &pbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
    glBufferData(GL_PIXEL_PACK_BUFFER, srcBytes, nullptr, GL_STREAM_READ);
    glBindTexture(GL_TEXTURE_2D, (GLuint)textureId);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTexture);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)prevPackBuffer);
    glFinish();

    CUgraphicsResource resource = NULL;
    MUresult result = muGraphicsGLRegisterBuffer(&resource, pbo, MU_GRAPHICS_REGISTER_FLAGS_READ_ONLY);
    if (result != MUSA_SUCCESS)
    {
        glDeleteBuffers(1, &pbo);
        OSG_WARN << "[CudaAlgorithm] Failed to register GL buffer " << pbo
                 << " with MUSA: " << (int)result << std::endl;
        return 0;
    }

    muGraphicsMapResources(1, &resource, 0);
    MUdeviceptr srcPtr = 0, dstPtr = 0; size_t mappedSize = 0;
    result = muGraphicsResourceGetMappedPointer(&srcPtr, &mappedSize, resource);
    if (result == MUSA_SUCCESS && srcPtr != 0 && mappedSize >= srcBytes)
        result = muMemAlloc(&dstPtr, dstBytes);
    if (result == MUSA_SUCCESS && dstPtr != 0)
    {
        bool useNorm = (outputType == 1 && mean != NULL && std != NULL);
        float m[3] = { 0.0f, 0.0f, 0.0f }, s[3] = { 1.0f, 1.0f, 1.0f };
        if (useNorm)
        {
            for (int i = 0; i < 3; ++i) { m[i] = mean[i]; s[i] = std[i]; }
        }
        dim3 block(16, 16);
        dim3 grid((dstWidth + 15) / 16, (dstHeight + 15) / 16);
        verseGLTextureToTensorKernel<<<grid, block>>>(
            (const uchar4*)srcPtr, srcWidth, srcHeight, (void*)dstPtr, channels,
            dstWidth, dstHeight, nhwc ? 1 : 0, asBGR ? 1 : 0, outputType,
            flipY ? 1 : 0, useNorm ? 1 : 0, m[0], m[1], m[2], s[0], s[1], s[2]);
        result = muCtxSynchronize();
    }
    muGraphicsUnmapResources(1, &resource, 0);
    muGraphicsUnregisterResource(resource);
    glDeleteBuffers(1, &pbo);
    if (result != MUSA_SUCCESS || dstPtr == 0)
    {
        if (dstPtr != 0) muMemFree(dstPtr);
        OSG_WARN << "[CudaAlgorithm] GPU texture conversion failed: " << (int)result << std::endl;
        return 0;
    }
    if (outBytes) *outBytes = dstBytes;
    return (CUdeviceptr)dstPtr;
#endif
}

void CudaAlgorithm::freeDeviceMemory(CUdeviceptr ptr)
{
    if (ptr != 0) muMemFree((MUdeviceptr)ptr);
}

CudaAlgorithm::TextureResource::TextureResource(osg::Texture* tex, int contextID, bool copyFromTexture)
:   texture(tex), resource(NULL), pbo(0)
{
    int w = tex->getTextureWidth(), h = tex->getTextureHeight(); GLenum dtype = GL_NONE;
    if (tex->getImage(0)) { w = tex->getImage(0)->s(); h = tex->getImage(0)->t(); }
    pixelFormat = tex->getImage(0) ? tex->getImage(0)->getPixelFormat() : tex->getSourceFormat();
    dataType = tex->getImage(0) ? tex->getImage(0)->getDataType() : tex->getSourceType();

    int bits = osg::Image::computePixelSizeInBits(pixelFormat, dataType);
    dataSize = w * h * bits / 8; width = w; height = h;
    if (w < 1 || h < 1)
        { OSG_NOTICE << "[TextureResource] Texture size must be greater than 0\n"; }
    else
    {
        glGenBuffers(1, &pbo);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
        glBufferData(GL_PIXEL_UNPACK_BUFFER, dataSize, nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        muGraphicsGLRegisterBuffer(&resource, pbo, musaGraphicsMapFlagsNone);

        osg::Texture::TextureObject* texObj = texture->getTextureObject(contextID);
        if (texObj && copyFromTexture)
        {
#if !defined(VERSE_EMBEDDED_GLES2) && !defined(VERSE_EMBEDDED_GLES3)
            glBindTexture(GL_TEXTURE_2D, texObj->id());
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
            glGetTexImage(GL_TEXTURE_2D, 0, pixelFormat, dataType, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, 0);
#else
            // GLES lacks glGetTexImage: skip the copy and warn only once, the PBO
            // content stays undefined until the user fills it via map/copy
            static bool warned = false;
            if (!warned)
            {
                OSG_WARN << "[TextureResource] Copying from the texture is skipped "
                         << "(glGetTexImage is unavailable on GLES)" << std::endl;
                warned = true;
            }
#endif
        }
    }
}

CudaAlgorithm::TextureResource::~TextureResource()
{
    if (resource != nullptr) muGraphicsUnregisterResource(resource);
    if (pbo) glDeleteBuffers(1, &pbo);
}

CUdeviceptr CudaAlgorithm::TextureResource::map(size_t& size, int contextID, bool copyFromTexture)
{
    osg::Texture::TextureObject* texObj = texture->getTextureObject(contextID);
    if (resource == 0) return 0;
    if (copyFromTexture && texObj)
    {
#if !defined(VERSE_EMBEDDED_GLES2) && !defined(VERSE_EMBEDDED_GLES3)
        glBindTexture(GL_TEXTURE_2D, texObj->id());
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
        glGetTexImage(GL_TEXTURE_2D, 0, pixelFormat, dataType, 0);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
#else
        // GLES lacks glGetTexImage: skip the copy and warn only once, the mapped
        // PBO then holds undefined data
        static bool warned = false;
        if (!warned)
        {
            OSG_WARN << "[TextureResource] Copying from the texture is skipped "
                     << "(glGetTexImage is unavailable on GLES)" << std::endl;
            warned = true;
        }
#endif
    }

    CUdeviceptr devicePtr = 0;
    muGraphicsMapResources(1, &resource, 0);
    muGraphicsResourceGetMappedPointer(&devicePtr, &size, resource);
    return devicePtr;
}

void CudaAlgorithm::TextureResource::unmap(int contextID, bool copyToTexture)
{
    if (resource == 0) return;
    muGraphicsUnmapResources(1, &resource, 0);

    osg::Texture::TextureObject* texObj = texture->getTextureObject(contextID);
    if (copyToTexture && texObj)
    {
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
        glBindTexture(GL_TEXTURE_2D, texObj->id());
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texture->getTextureWidth(), texture->getTextureHeight(),
                        pixelFormat, dataType, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
}

namespace osgVerse
{
    CUcontext CudaAlgorithm::initializeContext(int gpuID)
    {
        CUcontext cuContext = NULL;
        MUdevice cuDevice = 0; char deviceName[80];
        int numGpu = 0; muInit(0); muDeviceGetCount(&numGpu);
        if (gpuID < 0 || gpuID >= numGpu) return NULL;

        muDeviceGet(&cuDevice, gpuID);
        muDeviceGetName(deviceName, sizeof(deviceName), cuDevice);
        muCtxCreate(&cuContext, MU_CTX_SCHED_BLOCKING_SYNC, cuDevice);
        OSG_NOTICE << "[CudaAlgorithm] GPU in use: " << deviceName << std::endl;
        return cuContext;
    }

    void CudaAlgorithm::deinitializeContext(CUcontext context)
    {
        muCtxDestroy(context);
    }

    bool CudaAlgorithm::radixSort(const std::vector<unsigned int>& inValues, const std::vector<unsigned int>& inIDs,
                                  std::vector<unsigned int>& outIDs)
    {
        size_t numElements = inValues.size();
        if (numElements > inIDs.size()) return false;
        if (numElements != outIDs.size()) outIDs.resize(numElements);

        try
        {
            thrust::device_vector<unsigned int> d_values(inValues);
            thrust::device_vector<unsigned int> d_ids(inIDs);
            thrust::sort_by_key(thrust::device, d_values.begin(), d_values.end(), d_ids.begin());
            thrust::copy(d_ids.begin(), d_ids.end(), outIDs.begin());
        }
        catch (std::exception& ex)
            { OSG_NOTICE << "[CudaAlgorithm] Failed to sort: " << ex.what() << std::endl; return false; }
        return true;
    }
}

#ifndef MANA_AI_ONNXRUNTIMEENGINE
#define MANA_AI_ONNXRUNTIMEENGINE

#include <osg/Version>
#include <osg/Geometry>
#include <osg/Image>
#include <string>
#include <vector>
#include <functional>

namespace osgVerse
{

    class OnnxInferencer : public osg::Referenced
    {
    public:
        enum DeviceType { CPU, CUDA };
        enum DataLayout { Default = 0, ImageNCHW = Default, ImageNHWC };
        enum DataType { UnknownData, FloatData, UCharData, CharData, UShortData, ShortData, IntData, LongData,
                        StringData, BoolData, HalfData, DoubleData, UIntData, ULongData, Complex64, Complex128 };
        typedef std::function<void (size_t, bool)> FinishedCallback;

        OnnxInferencer(const std::wstring& modelPath, DeviceType type, int deviceID = 0);
        void setModelDataLayout(bool inputLayer, const std::string& name, DataLayout layout);

        std::string getModelDescription() const;
        std::vector<std::string> getModelLayerNames(bool inputLayer) const;
        std::vector<int64_t> getModelShapes(bool inputLayer, const std::string& name) const;
        DataType getModelDataType(bool inputLayer, const std::string& name) const;

        bool addInput(const std::vector<std::vector<float>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<unsigned char>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<char>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<unsigned short>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<short>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<unsigned int>>& values, const std::string& inName);
        bool addInput(const std::vector<std::vector<int>>& values, const std::string& inName);
        bool addInput(const std::vector<osg::Image*>& images, const std::string& inName);
        bool addCudaResourceInput(osg::Referenced* value, const std::string& inName, int gpuID = 0);

        /** Add a GPU execution-provider input (CUDA or MUSA) directly from an OpenGL texture object id.
            The current GL context must own `textureId`, and its storage should be RGBA8.
            The texture is converted to the model's input shape/channels/layout on GPU.
            Optional mean/std (3 values in model channel order) apply (x/255 - mean)/std, and
            flipY flips the source texture vertically (GL bottom-up to top-down). */
        bool addTextureInput(unsigned int textureId, int width, int height, const std::string& inName,
                             int gpuID = 0, bool asBGR = true, const float* mean = NULL,
                             const float* std = NULL, bool flipY = false);

        bool run(FinishedCallback cb = NULL);
        bool getOutput(std::vector<float>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<unsigned char>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<char>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<unsigned short>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<short>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<unsigned int>& values, unsigned int index = 0) const;
        bool getOutput(std::vector<int>& values, unsigned int index = 0) const;

        static osg::Image* convertImage(osg::Image* in, DataType type, const std::vector<int64_t>& shapes,
                                        DataLayout layout = ImageNCHW, bool asBGR = true,
                                        const float* mean = NULL, const float* std = NULL);
        static std::vector<float> computeSoftmax(const std::vector<float>& logits);

    protected:
        virtual ~OnnxInferencer();
        void* _handle;
    };

}

#endif

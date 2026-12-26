#include <onnxruntime_cxx_api.h>
#ifdef VERSE_USE_MUSA
#   include <musa_provider_options.h>
#endif
#include "OnnxRuntimeEngine.h"
#include "pipeline/Utilities.h"
#include <osg/io_utils>
#include <osgDB/ConvertUTF>
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
using namespace osgVerse;

namespace
{
#if defined(VERSE_USE_CUDA) || defined(VERSE_USE_MUSA)
#  ifdef VERSE_USE_MUSA
    const char* kGpuMemoryInfoName = "MUSA";
#  else
    const char* kGpuMemoryInfoName = "Cuda";
#  endif
#endif

    class OnnxWrapper
    {
    public:
        ~OnnxWrapper() { freeTemporaryData(); }

        OnnxWrapper(const std::wstring& modelPath, OnnxInferencer::DeviceType type, int deviceID)
            : _env(ORT_LOGGING_LEVEL_WARNING, "OnnxInferencer"), _session(nullptr)
        {
            Ort::SessionOptions session_options;
            session_options.SetIntraOpNumThreads(1);
            session_options.SetInterOpNumThreads(1);
            session_options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
            session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);

            Ort::Status status(nullptr);
#ifdef VERSE_USE_CUDA
            if (type == OnnxInferencer::CUDA)
                status = Ort::Status(OrtSessionOptionsAppendExecutionProvider_CUDA(session_options, deviceID));
#elif defined(VERSE_USE_MUSA)
            if (type == OnnxInferencer::CUDA)
            {
                OrtMUSAProviderOptions musa_options; musa_options.device_id = deviceID;
                try { session_options.AppendExecutionProvider_MUSA(musa_options); }
                catch (const Ort::Exception& e)
                {
                    OSG_NOTICE << "[OnnxInferencer] Failed to load MUSA provider: " << e.what() << "\n";
                }
            }
#endif
            //else if (type == OnnxInferencer::OneDNN)
            //    status = Ort::Status(OrtSessionOptionsAppendExecutionProvider_Dnnl(session_options, deviceID));
            //else if (type == OnnxInferencer::TensorRT)
            //    status = Ort::Status(OrtSessionOptionsAppendExecutionProvider_Tensorrt(session_options, deviceID));

            if (!status.IsOK())
                { OSG_NOTICE << "[OnnxInferencer] Failed to load provider: " << status.GetErrorMessage() << "\n"; }
            try
            {
#ifdef _WIN32
                _session = Ort::Session(_env, modelPath.c_str(), session_options);
#else
                std::string modelPath2 = osgVerse::StringAuxiliary::convertUTF16toUTF8(modelPath);
                _session = Ort::Session(_env, modelPath2.c_str(), session_options);
#endif
                initializeModelInformation();
            }
            catch (const Ort::Exception& e) { OSG_NOTICE << "[OnnxInferencer] ONNX error: " << e.what() << std::endl; }
            catch (const std::exception& e) { OSG_NOTICE << "[OnnxInferencer] error: " << e.what() << std::endl; }
        }

        std::string getTensorInformation(const std::string& name, bool asInput) const
        {
            std::map<std::string, std::vector<int64_t>>::const_iterator it0 =
                asInput ? _modelInfo.inputShapes.find(name) : _modelInfo.outputShapes.find(name);
            std::map<std::string, ONNXTensorElementDataType>::const_iterator it1 =
                asInput ? _modelInfo.inputTypes.find(name) : _modelInfo.outputTypes.find(name);

            std::string info(name);
            if (it1 != _modelInfo.inputTypes.end() || it1 != _modelInfo.outputTypes.end())
                info += std::string("/") + getDataTypeName(it1->second);
            if (it0 != _modelInfo.inputShapes.end() || it0 != _modelInfo.outputShapes.end())
            for (size_t i = 0; i < it0->second.size(); ++i)
                info += "/" + std::to_string(it0->second[i]);
            return info;
        }

        struct ModelInformation
        {
            std::vector<std::string> inputNames, outputNames;
            std::map<std::string, std::vector<int64_t>> inputShapes, outputShapes;
            std::map<std::string, ONNXTensorElementDataType> inputTypes, outputTypes;
            std::map<std::string, OnnxInferencer::DataLayout> inputLayouts, outputLayouts;
            std::string description;
        };
        ModelInformation& getModelInformation() { return _modelInfo; }
        const ModelInformation& getModelInformation() const { return _modelInfo; }

        struct InferenceWorkData
        {
            std::vector<std::string> inNames, outNames;
            std::vector<Ort::Value> inputs, outputs;
            std::vector<uint64_t> temporaryDeviceData;
            std::vector<osg::ref_ptr<CudaAlgorithm::TextureResource>> temporaryResources;
            OnnxInferencer::FinishedCallback callback;
            bool finished, failed;
            InferenceWorkData()
                : callback(NULL), finished(false), failed(false) {}
        };
        InferenceWorkData& getWorkData() { return _work; }

        void freeTemporaryData()
        {
            for (size_t i = 0; i < _work.temporaryDeviceData.size(); ++i)
                CudaAlgorithm::freeDeviceMemory((CUdeviceptr)_work.temporaryDeviceData[i]);
            _work.temporaryDeviceData.clear();
            for (size_t i = 0; i < _work.temporaryResources.size(); ++i)
                if (_work.temporaryResources[i].valid()) _work.temporaryResources[i]->unmap(0, false);
            _work.temporaryResources.clear();
        }

        static const char* getDataTypeName(ONNXTensorElementDataType type)
        {
            switch (type)
            {
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED: return "Undefined";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT: return "Float";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8: return "UInt8";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8: return "Int8";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16: return "UInt16";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16: return "Int16";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32: return "Int32";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: return "Int64";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_STRING: return "String";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL: return "Boolean";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: return "HalfFloat";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE: return "Double";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32: return "UInt32";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64: return "UInt64";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_COMPLEX64: return "Complex64";
            case ONNX_TENSOR_ELEMENT_DATA_TYPE_COMPLEX128: return "Complex128";
            }
            return "Unknown";
        }

        static void runCallback(void* userData, Ort::Value* outputs, size_t numOutputs, OrtStatus* status)
        {
            OnnxWrapper* wrapper = (OnnxWrapper*)userData;
            wrapper->_work.outNames = wrapper->_modelInfo.outputNames;
            wrapper->_work.failed = (status != NULL); wrapper->_work.finished = true;
            if (wrapper->_work.callback) (wrapper->_work.callback)(numOutputs, status == NULL);
        }

        template<typename T>
        Ort::Value createInput(const std::vector<std::vector<T>>& values,
                               ONNXTensorElementDataType type, const std::string& checkInName)
        {
            Ort::Value tensor(nullptr); if (values.empty()) return tensor;
            std::vector<int64_t> shapes = { (int64_t)values.size(), (int64_t)values[0].size() };
            OnnxInferencer::DataLayout outLayout = OnnxInferencer::Default;
            if (checkValidation(checkInName, shapes, outLayout, type, true))
            {
                tensor = Ort::Value::CreateTensor(_allocator, shapes.data(), shapes.size(), type);
                T* ptr = tensor.GetTensorMutableData<T>(); size_t totalSize = 0;
                for (size_t i = 0; i < values.size(); ++i)
                {
                    const std::vector<T>& subValues = values[i];
                    size_t size = subValues.size() * sizeof(T);
                    memcpy(ptr + totalSize, subValues.data(), size); totalSize += size;
                }
            }
            return tensor;
        }

        Ort::Value createInput(CudaAlgorithm::TextureResource* tr, const std::string& checkInName, int gpuID)
        {
            Ort::Value tensor(nullptr);
#if defined(VERSE_USE_CUDA) || defined(VERSE_USE_MUSA)
            Ort::MemoryInfo memory_info(kGpuMemoryInfoName, OrtArenaAllocator, gpuID, OrtMemTypeDefault);
            OnnxInferencer::DataLayout outLayout = OnnxInferencer::ImageNCHW;
            int channels = osg::Image::computeNumComponents(tr->getPixelFormat());
            std::vector<int64_t> shapes = { 1, channels, tr->getHeight(), tr->getWidth() };
            ONNXTensorElementDataType elemType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
            if (tr->getDataType() == GL_UNSIGNED_BYTE) elemType = ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
            else if (tr->getDataType() == GL_FLOAT) elemType = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
            if (elemType == ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED)
            {
                OSG_NOTICE << "[OnnxInferencer] Input image type unsupported: " << std::hex
                           << tr->getDataType() << "\n";
                return tensor;
            }
            if (!checkValidation(checkInName, shapes, outLayout, elemType, true)) return tensor;
            size_t mappedSize = 0;
            CUdeviceptr cudaPtr = tr->map(mappedSize, 0, false);
            if (cudaPtr == 0) return tensor;
            tensor = Ort::Value::CreateTensor(memory_info, (void*)cudaPtr, tr->getDataSize(), shapes.data(),
                                              shapes.size(), elemType);
            if (!tensor) { tr->unmap(0, false); return tensor; }
            _work.temporaryResources.push_back(tr);
            return tensor;
#else
            (void)tr; (void)checkInName; (void)gpuID;
            OSG_NOTICE << "[OnnxInferencer] GPU resource input requires a CUDA or MUSA build\n";
            return tensor;
#endif
        }

        Ort::Value createInput(unsigned int textureId, int width, int height, const std::string& checkInName,
                               int gpuID, bool asBGR, const float* mean, const float* std, bool flipY)
        {
            Ort::Value tensor(nullptr);
#if defined(VERSE_USE_CUDA) || defined(VERSE_USE_MUSA)
            if (textureId == 0 || width <= 0 || height <= 0) return tensor;
            std::map<std::string, ONNXTensorElementDataType>::const_iterator typeItr =
                _modelInfo.inputTypes.find(checkInName);
            std::map<std::string, std::vector<int64_t>>::const_iterator shapeItr =
                _modelInfo.inputShapes.find(checkInName);
            if (typeItr == _modelInfo.inputTypes.end() || shapeItr == _modelInfo.inputShapes.end())
            {
                OSG_NOTICE << "[OnnxInferencer] Unknown input layer for texture: " << checkInName << "\n";
                return tensor;
            }

            ONNXTensorElementDataType elemType = typeItr->second;
            if (elemType != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT && elemType != ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8)
            {
                OSG_NOTICE << "[OnnxInferencer] GPU texture input type unsupported: "
                           << getDataTypeName(elemType) << "\n";
                return tensor;
            }
            OnnxInferencer::DataLayout modelLayout = _modelInfo.inputLayouts[checkInName];
            const std::vector<int64_t>& modelShapes = shapeItr->second;
            if (modelShapes.size() != 4)
            {
                OSG_NOTICE << "[OnnxInferencer] GPU texture input expects a 4D image model input\n";
                return tensor;
            }

            int channels = 3, dstW = width, dstH = height;
            if (modelLayout == OnnxInferencer::ImageNHWC)
            {
                if (modelShapes[3] > 0) channels = (int)modelShapes[3];
                if (modelShapes[1] > 0) dstH = (int)modelShapes[1];
                if (modelShapes[2] > 0) dstW = (int)modelShapes[2];
            }
            else
            {
                if (modelShapes[1] > 0) channels = (int)modelShapes[1];
                if (modelShapes[2] > 0) dstH = (int)modelShapes[2];
                if (modelShapes[3] > 0) dstW = (int)modelShapes[3];
            }
            if (channels < 1 || channels > 4) return tensor;

            std::vector<int64_t> shapes = { 1, channels, dstH, dstW };
            OnnxInferencer::DataLayout outLayout = OnnxInferencer::ImageNCHW;
            if (!checkValidation(checkInName, shapes, outLayout, elemType, true)) return tensor;

            size_t tensorBytes = 0;
            CUdeviceptr cudaPtr = CudaAlgorithm::convertGLTextureToTensor(
                textureId, width, height, channels, dstW, dstH,
                outLayout == OnnxInferencer::ImageNHWC, (elemType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) ? 1 : 0,
                asBGR, &tensorBytes, mean, std, flipY);
            if (cudaPtr == 0) return tensor;
            Ort::MemoryInfo memory_info(kGpuMemoryInfoName, OrtArenaAllocator, gpuID, OrtMemTypeDefault);
            tensor = Ort::Value::CreateTensor(memory_info, (void*)cudaPtr, tensorBytes, shapes.data(),
                                              shapes.size(), elemType);
            if (!tensor) { CudaAlgorithm::freeDeviceMemory(cudaPtr); return tensor; }
            _work.temporaryDeviceData.push_back((uint64_t)cudaPtr);
            return tensor;
#else
            (void)textureId; (void)width; (void)height; (void)checkInName; (void)gpuID; (void)asBGR;
            (void)mean; (void)std; (void)flipY;
            OSG_NOTICE << "[OnnxInferencer] GPU texture input requires a CUDA or MUSA build\n";
            return tensor;
#endif
        }

        Ort::Value createInput(const std::vector<osg::Image*>& images, const std::string& checkInName)
        {
            // FIXME: use Ort::IoBinding to improve tensor data copying
            Ort::Value tensor(nullptr); osg::Image* firstImage = NULL;
            OnnxInferencer::DataLayout outLayout = OnnxInferencer::ImageNCHW;
            if (images.empty()) return tensor; else firstImage = images.front();

            int64_t channels = osg::Image::computeNumComponents(firstImage->getPixelFormat()), totalSize = 0;
            std::vector<int64_t> shapes = { (int64_t)images.size(), channels, firstImage->t(), firstImage->s() };
            switch (firstImage->getDataType())
            {
            case GL_UNSIGNED_BYTE:
                if (checkValidation(checkInName, shapes, outLayout, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8, true))
                {
                    tensor = Ort::Value::CreateTensor(_allocator, shapes.data(), shapes.size(),
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8);
                    unsigned char* ptr = tensor.GetTensorMutableData<unsigned char>();
                    for (size_t i = 0; i < images.size(); ++i)
                    {
                        osg::Image* img = images[i]; int size = img->getTotalSizeInBytes();
                        if (outLayout == OnnxInferencer::ImageNHWC) memcpy(ptr + totalSize, img->data(), size);
                        else copyDataNCHW<unsigned char>(ptr + totalSize, *img, size, channels); totalSize += size;
                    }
                } break;
            case GL_FLOAT:
                if (checkValidation(checkInName, shapes, outLayout, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, true))
                {
                    tensor = Ort::Value::CreateTensor(_allocator, shapes.data(), shapes.size(),
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
                    float* ptr = tensor.GetTensorMutableData<float>();
                    for (size_t i = 0; i < images.size(); ++i)
                    {
                        osg::Image* img = images[i]; int size = img->getTotalSizeInBytes();
                        if (outLayout == OnnxInferencer::ImageNHWC) memcpy(ptr + totalSize, img->data(), size);
                        else copyDataNCHW<float>(ptr + totalSize, *img, size, channels); totalSize += size;
                    }
                } break;
            default:
                OSG_NOTICE << "[OnnxInferencer] Input image type unsupported: " << std::hex
                           << firstImage->getDataType() << "\n"; break;
            }
            return tensor;
        }

        bool checkValidation(const std::string& n, std::vector<int64_t>& shapes, OnnxInferencer::DataLayout& outLayout,
                             ONNXTensorElementDataType type, bool asInput)
        {
            const std::vector<std::string>& names = asInput ? _modelInfo.inputNames : _modelInfo.outputNames;
            if (std::find(names.begin(), names.end(), n) == names.end()) return false;

            std::vector<int64_t>& shapes0 = asInput ? _modelInfo.inputShapes[n] : _modelInfo.outputShapes[n];
            ONNXTensorElementDataType type0 = asInput ? _modelInfo.inputTypes[n] : _modelInfo.outputTypes[n];
            outLayout = asInput ? _modelInfo.inputLayouts[n] : _modelInfo.outputLayouts[n];
            if (type0 == type && shapes0.size() == shapes.size())
            {
                bool diff = false; size_t num = shapes.size();
                if (outLayout == OnnxInferencer::ImageNHWC && num >= 3)
                {
                    int64_t tmp = 0; tmp = shapes[num - 3];  // temp channel
                    shapes[num - 3] = shapes[num - 2]; shapes[num - 2] = shapes[num - 1];
                    shapes[num - 1] = tmp;  // change from NCHW to NHWC
                }

                for (size_t i = 0; i < num; ++i)
                {
                    if (shapes0[i] < 0 || shapes[i] < 0) continue;  // dynamic
                    if (shapes0[i] != shapes[i]) diff = true;
                }
                if (!diff) return true;
            }

            std::string info; for (size_t i = 0; i < shapes.size(); ++i) info += "/" + std::to_string(shapes[i]);
            OSG_NOTICE << "[OnnxInferencer] Failed to check validation of tensor: Expected = "
                       << getTensorInformation(n, asInput) << "; Current = " << n << "/"
                       << getDataTypeName(type) << info << std::endl; return false;
        }

        void runSync(const std::vector<std::string>& inNameStrings,
                     const std::vector<Ort::Value>& inTensors, std::vector<Ort::Value>& outTensors)
        {
            std::vector<const char*> inNames, outNames;
            const std::vector<std::string>& inputNames = inNameStrings.empty() ? _modelInfo.inputNames : inNameStrings;
            for (size_t i = 0; i < inputNames.size(); ++i) inNames.push_back(inputNames[i].c_str());
            for (size_t i = 0; i < _modelInfo.outputNames.size(); ++i) outNames.push_back(_modelInfo.outputNames[i].c_str());

            Ort::RunOptions options; size_t inTensorSize = osg::minimum(inTensors.size(), inNames.size());
            try
            {
                std::vector<Ort::Value> results = _session.Run(options, inNames.data(), inTensors.data(), inTensorSize,
                                                               outNames.data(), outNames.size());  // FIXME: implement RunAsync
                outTensors.swap(results);
                freeTemporaryData();
                runCallback(this, outTensors.data(), outTensors.size(), NULL);
            }
            catch (std::exception& e)
            {
                freeTemporaryData();
                OSG_NOTICE << "[OnnxInferencer] Running exception: " << e.what() << std::endl;
            }
        }

    protected:
        void initializeModelInformation()
        {
            Ort::ModelMetadata metadata = _session.GetModelMetadata();
            Ort::AllocatedStringPtr descr_ptr = metadata.GetDescriptionAllocated(_allocator);
            if (descr_ptr) _modelInfo.description = std::string(descr_ptr.get());

            size_t num_inputs = _session.GetInputCount();
            for (size_t i = 0; i < num_inputs; ++i)
            {
                Ort::AllocatedStringPtr name_ptr = _session.GetInputNameAllocated(i, _allocator);
                Ort::TypeInfo type_info = _session.GetInputTypeInfo(i);
                Ort::ConstTensorTypeAndShapeInfo tensor_info = type_info.GetTensorTypeAndShapeInfo();
                
                std::string name(name_ptr.get()); _modelInfo.inputNames.push_back(name);
                _modelInfo.inputShapes[name] = tensor_info.GetShape();
                _modelInfo.inputTypes[name] = tensor_info.GetElementType();
                _modelInfo.inputLayouts[name] = OnnxInferencer::Default;
            }

            size_t num_outputs = _session.GetOutputCount();
            for (size_t i = 0; i < num_outputs; ++i)
            {
                Ort::AllocatedStringPtr name_ptr = _session.GetOutputNameAllocated(i, _allocator);
                Ort::TypeInfo type_info = _session.GetOutputTypeInfo(i);
                Ort::ConstTensorTypeAndShapeInfo tensor_info = type_info.GetTensorTypeAndShapeInfo();

                std::string name(name_ptr.get()); _modelInfo.outputNames.push_back(name);
                _modelInfo.outputShapes[name] = tensor_info.GetShape();
                _modelInfo.outputTypes[name] = tensor_info.GetElementType();
                _modelInfo.outputLayouts[name] = OnnxInferencer::Default;
            }
        }

        template<typename T> void copyDataNCHW(T* ptr, osg::Image& img, int size, int channels)
        {
            if (channels > 1)
            {
                T* data = (T*)img.data(); int idx = 0, pixels = size / (sizeof(T) * channels);
                for (int c = 0; c < channels; ++c) for (int i = 0; i < pixels; ++i)
                    ptr[idx++] = *(data + i * channels + c);
            }
            else
                memcpy(ptr, img.data(), size);
        }

        Ort::Env _env;
        Ort::Session _session;
        Ort::AllocatorWithDefaultOptions _allocator;
        ModelInformation _modelInfo;
        InferenceWorkData _work;
    };
}

OnnxInferencer::OnnxInferencer(const std::wstring& modelPath, DeviceType type, int deviceID)
    : _handle(NULL)
{
    OSG_NOTICE << "[OnnxInferencer] Compiled with ORT_API_VERSION: " << ORT_API_VERSION << std::endl;    
    try { _handle = new OnnxWrapper(modelPath, type, deviceID); }
    catch (std::exception& e) { OSG_WARN << "[OnnxInferencer] Failed to load model: " << e.what() << "\n"; }
}

OnnxInferencer::~OnnxInferencer()
{ OnnxWrapper* w = (OnnxWrapper*)_handle; if (w) delete w; }

void OnnxInferencer::setModelDataLayout(bool in, const std::string& name, DataLayout layout)
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return;
    OnnxWrapper::ModelInformation& info = w->getModelInformation();
    std::map<std::string, OnnxInferencer::DataLayout>::iterator itr;
    if (in) { itr = info.inputLayouts.find(name); if (itr != info.inputLayouts.end()) itr->second = layout; }
    else { itr = info.outputLayouts.find(name); if (itr != info.outputLayouts.end()) itr->second = layout; }
}

std::string OnnxInferencer::getModelDescription() const
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return "";
    const OnnxWrapper::ModelInformation& info = w->getModelInformation();
    std::map<std::string, ONNXTensorElementDataType>::const_iterator it2;
    std::stringstream ss; ss << info.description;

    ss << std::endl << "Input layers: ";
    for (size_t i = 0; i < info.inputNames.size(); ++i)
        ss << w->getTensorInformation(info.inputNames[i], true) << "; ";
    ss << std::endl << "Output layers: ";
    for (size_t i = 0; i < info.outputNames.size(); ++i)
        ss << w->getTensorInformation(info.outputNames[i], false) << "; ";
    ss << std::endl; return ss.str();
}

std::vector<std::string> OnnxInferencer::getModelLayerNames(bool in) const
{
    std::vector<std::string> s; OnnxWrapper* w = (OnnxWrapper*)_handle;
    if (w) s = in ? w->getModelInformation().inputNames : w->getModelInformation().outputNames; return s;
}

std::vector<int64_t> OnnxInferencer::getModelShapes(bool in, const std::string& name) const
{
    std::vector<int64_t> s; OnnxWrapper* w = (OnnxWrapper*)_handle;
    if (w)
    {
        const OnnxWrapper::ModelInformation& info = w->getModelInformation();
        std::map<std::string, std::vector<int64_t>>::const_iterator itr;
        if (in) { itr = info.inputShapes.find(name); if (itr != info.inputShapes.end()) return itr->second; }
        else { itr = info.outputShapes.find(name); if (itr != info.outputShapes.end()) return itr->second; }
    }
    return s;
}

OnnxInferencer::DataType OnnxInferencer::getModelDataType(bool in, const std::string& name) const
{
    OnnxWrapper* w = (OnnxWrapper*)_handle;
    if (w)
    {
        const OnnxWrapper::ModelInformation& info = w->getModelInformation();
        std::map<std::string, ONNXTensorElementDataType>::const_iterator itr;
        if (in) { itr = info.inputTypes.find(name); if (itr != info.inputTypes.end()) return (DataType)itr->second; }
        else { itr = info.outputTypes.find(name); if (itr != info.outputTypes.end()) return (DataType)itr->second; }
    }
    return UnknownData;
}

#define INPUT_TENSOR(values, inName, type) \
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false; \
    Ort::Value tensor = w->createInput(values, type, inName); if (!tensor) return false; \
    OnnxWrapper::InferenceWorkData& work = w->getWorkData(); \
    work.inputs.push_back(std::move(tensor)); work.inNames.push_back(inName); return true;

bool OnnxInferencer::addInput(const std::vector<std::vector<float>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT); }
bool OnnxInferencer::addInput(const std::vector<std::vector<unsigned char>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8); }
bool OnnxInferencer::addInput(const std::vector<std::vector<char>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8); }
bool OnnxInferencer::addInput(const std::vector<std::vector<unsigned short>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16); }
bool OnnxInferencer::addInput(const std::vector<std::vector<short>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16); }
bool OnnxInferencer::addInput(const std::vector<std::vector<unsigned int>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32); }
bool OnnxInferencer::addInput(const std::vector<std::vector<int>>& values, const std::string& inName)
{ INPUT_TENSOR(values, inName, ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32); }

bool OnnxInferencer::addInput(const std::vector<osg::Image*>& images, const std::string& inName)
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false;
    Ort::Value value = w->createInput(images, inName); if (!value) return false;

    OnnxWrapper::InferenceWorkData& work = w->getWorkData();
    work.inputs.push_back(std::move(value));
    work.inNames.push_back(inName); return true;
}

bool OnnxInferencer::addCudaResourceInput(osg::Referenced* inValue, const std::string& inName, int gpuID)
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false;
    CudaAlgorithm::TextureResource* tr = dynamic_cast<CudaAlgorithm::TextureResource*>(inValue);
    if (!tr) { OSG_NOTICE << "[OnnxInferencer] Not a valid CUDA resource\n"; return false; }

    Ort::Value value = w->createInput(tr, inName, gpuID); if (!value) return false;
    OnnxWrapper::InferenceWorkData& work = w->getWorkData();
    work.inputs.push_back(std::move(value));
    work.inNames.push_back(inName); return true;
}

bool OnnxInferencer::addTextureInput(unsigned int textureId, int width, int height,
                                     const std::string& inName, int gpuID, bool asBGR,
                                     const float* mean, const float* std, bool flipY)
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false;
    Ort::Value value = w->createInput(textureId, width, height, inName, gpuID, asBGR, mean, std, flipY);
    if (!value) return false;
    OnnxWrapper::InferenceWorkData& work = w->getWorkData();
    work.inputs.push_back(std::move(value));
    work.inNames.push_back(inName); return true;
}

bool OnnxInferencer::run(FinishedCallback cb)
{
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false;
    OnnxWrapper::InferenceWorkData& work = w->getWorkData();
    if (work.inputs.empty()) return false; else work.callback = cb;

    work.outputs.clear(); work.outNames.clear(); work.finished = false;
    try { w->runSync(work.inNames, work.inputs, work.outputs); return true; }
    catch (std::exception& e) { OSG_WARN << "[OnnxInferencer] Failed to run model: " << e.what() << "\n"; }
    return false;
}

#define OUTPUT_TENSOR(values, index, type) \
    OnnxWrapper* w = (OnnxWrapper*)_handle; if (!w) return false; \
    OnnxWrapper::InferenceWorkData& work = w->getWorkData(); if (work.outputs.size() <= index) return false; \
    Ort::Value& tensor = work.outputs[index]; size_t count = tensor.GetTensorTypeAndShapeInfo().GetElementCount(); \
    type* data = tensor.GetTensorMutableData<type>(); if (!data) return false; \
    values.assign(data, data + count); return true;

bool OnnxInferencer::getOutput(std::vector<float>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, float); }
bool OnnxInferencer::getOutput(std::vector<unsigned char>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, unsigned char); }
bool OnnxInferencer::getOutput(std::vector<char>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, char); }
bool OnnxInferencer::getOutput(std::vector<unsigned short>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, unsigned short); }
bool OnnxInferencer::getOutput(std::vector<short>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, short); }
bool OnnxInferencer::getOutput(std::vector<unsigned int>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, unsigned int); }
bool OnnxInferencer::getOutput(std::vector<int>& v, unsigned int id) const { OUTPUT_TENSOR(v, id, int); }

osg::Image* OnnxInferencer::convertImage(osg::Image* img0, DataType type, const std::vector<int64_t>& shapes,
                                         DataLayout layout, bool asBGR, const float* mean, const float* std)
{
    size_t shapeCount = shapes.size(); if (!img0 || shapeCount < 3) return img0;
    int channels = shapeCount > 3 ? (int)shapes[1] : (int)shapes[0],
        w = (int)shapes.back(), h = (int)shapes[shapeCount - 2];
    if (channels > 4 || layout == ImageNHWC)
    {
        channels = (int)shapes.back(); w = (int)shapes[shapeCount - 2];
        h = shapeCount > 3 ? (int)shapes[1] : (int)shapes[0];
    }

    GLenum pixelFmt = asBGR ? GL_BGRA : GL_RGBA, dataType = GL_UNSIGNED_BYTE, internalFmt = GL_RGBA8;
    switch (type)
    {
    case HalfData:
        switch (channels)
        {
        case 1: pixelFmt = GL_LUMINANCE; internalFmt = GL_LUMINANCE16F_ARB; break;
        case 2: pixelFmt = GL_RG; internalFmt = GL_RG16F; break;
        case 3: pixelFmt = asBGR ? GL_BGR : GL_RGB; internalFmt = GL_RGB16F_ARB; break;
        case 4: pixelFmt = asBGR ? GL_BGRA : GL_RGBA; internalFmt = GL_RGBA16F_ARB; break;
        }
        dataType = GL_HALF_FLOAT; break;
    case FloatData:
        switch (channels)
        {
        case 1: pixelFmt = GL_LUMINANCE; internalFmt = GL_LUMINANCE32F_ARB; break;
        case 2: pixelFmt = GL_RG; internalFmt = GL_RG32F; break;
        case 3: pixelFmt = asBGR ? GL_BGR : GL_RGB; internalFmt = GL_RGB32F_ARB; break;
        case 4: pixelFmt = asBGR ? GL_BGRA : GL_RGBA; internalFmt = GL_RGBA32F_ARB; break;
        }
        dataType = GL_FLOAT; break;
    case UCharData:
        switch (channels)
        {
        case 1: pixelFmt = GL_LUMINANCE; internalFmt = GL_LUMINANCE8; break;
        case 2: pixelFmt = GL_RG; internalFmt = GL_RG8; break;
        case 3: pixelFmt = asBGR ? GL_BGR : GL_RGB; internalFmt = GL_RGB8; break;
        case 4: pixelFmt = asBGR ? GL_BGRA : GL_RGBA; internalFmt = GL_RGBA8; break;
        }
        dataType = GL_UNSIGNED_BYTE; break;
    case UShortData:
        switch (channels)
        {
        case 1: pixelFmt = GL_LUMINANCE; internalFmt = GL_LUMINANCE16; break;
        case 2: pixelFmt = GL_RG; internalFmt = GL_RG16UI; break;
        case 3: pixelFmt = asBGR ? GL_BGR : GL_RGB; internalFmt = GL_RGB16UI_EXT; break;
        case 4: pixelFmt = asBGR ? GL_BGRA : GL_RGBA; internalFmt = GL_RGBA16UI_EXT; break;
        }
        dataType = GL_UNSIGNED_SHORT;break;
    case UIntData:
        switch (channels)
        {
        case 1: pixelFmt = GL_LUMINANCE; internalFmt = GL_LUMINANCE32I_EXT; break;
        case 2: pixelFmt = GL_RG; internalFmt = GL_RG32UI; break;
        case 3: pixelFmt = asBGR ? GL_BGR : GL_RGB; internalFmt = GL_RGB32UI_EXT; break;
        case 4: pixelFmt = asBGR ? GL_BGRA : GL_RGBA; internalFmt = GL_RGBA32UI_EXT; break;
        }
        dataType = GL_UNSIGNED_INT; break;
    }

    osg::ref_ptr<osg::Image> img = new osg::Image;
    img->allocateImage(img0->s(), img0->t(), 1, pixelFmt, dataType);
    img->setInternalTextureFormat(internalFmt);
    for (int y = 0; y < img0->t(); ++y) for (int x = 0; x < img0->s(); ++x)
    {
        osg::Vec4 color = img0->getColor(x, y);
        if (mean != NULL && std != NULL && dataType == GL_FLOAT)
        {
            if (channels == 1 && std[0] != 0.0f)
                color[0] = (color[0] - mean[0]) / std[0];
            else if (channels >= 3)
            {
                float c[3] = { asBGR ? color[2] : color[0], color[1], asBGR ? color[0] : color[2] };
                for (int i = 0; i < 3; ++i)
                    if (std[i] != 0.0f) c[i] = (c[i] - mean[i]) / std[i];
                color[0] = asBGR ? c[2] : c[0]; color[1] = c[1]; color[2] = asBGR ? c[0] : c[2];
            }
        }
        img->setColor(color, x, y);
    }

    if (w > 0 && h > 0 && (img->s() != w || img->t() != h)) img->scaleImage(w, h, 1);
    else if (w > 0 && img->s() != w) img->scaleImage(w, img->t(), 1);
    else if (h > 0 && img->t() != h) img->scaleImage(img->s(), h, 1);
    if (img->getOrigin() == osg::Image::BOTTOM_LEFT) img->flipVertical();
    return img.release();
}

std::vector<float> OnnxInferencer::computeSoftmax(const std::vector<float>& logits)
{
    size_t size = logits.size(); std::vector<float> probabilities(size);
    float total = 0.0f, maxValue = *(std::max_element(logits.begin(), logits.end()));

    for (size_t i = 0; i < size; ++i) total += std::exp(logits[i] - maxValue);
    for (size_t i = 0; i < size; ++i)
        probabilities[i] = std::exp(logits[i] - maxValue) / total;
    return probabilities;
}

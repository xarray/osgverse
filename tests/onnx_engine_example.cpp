#include <osg/io_utils>
#include <osg/LightSource>
#include <osg/Texture2D>
#include <osg/MatrixTransform>
#include <osg/GraphicsContext>
#include <osg/Program>
#include <osg/Shader>
#include <osg/State>
#include <osg/Uniform>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgDB/ConvertUTF>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <sstream>

#include <VerseCommon.h>
#include <ai/OnnxRuntimeEngine.h>
#include <ai/Utilities.h>
#include <modeling/Utilities.h>
#include <pipeline/Drawer2D.h>
#include <pipeline/ExternalTexture2D.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>

#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

struct YoloDetection
{
    float x, y, w, h;
    float confidence;
    int class_id;

    static float sigmoid(float x)
    { return 1.0f / (1.0f + std::exp(-x)); }

    static float calculateIOU(const YoloDetection& box1, const YoloDetection& box2)
    {
        float inter_x1 = osg::maximum(box1.x, box2.x);
        float inter_y1 = osg::maximum(box1.y, box2.y);
        float inter_x2 = osg::minimum(box1.x + box1.w, box2.x + box2.w);
        float inter_y2 = osg::minimum(box1.y + box1.h, box2.y + box2.h);
        float inter_area = osg::maximum(0.0f, inter_x2 - inter_x1) * osg::maximum(0.0f, inter_y2 - inter_y1);
        float union_area = box1.w * box1.h + box2.w * box2.h - inter_area;
        return inter_area / (union_area + 1e-6f);
    }

    static std::vector<YoloDetection> applyNMS(std::vector<YoloDetection>& detections, float iou_threshold = 0.5f)
    {
        std::vector<YoloDetection> final_detections;
        std::sort(detections.begin(), detections.end(), [](const YoloDetection& a, const YoloDetection& b)
        { return a.confidence > b.confidence; });

        std::vector<bool> suppressed(detections.size(), false);
        for (size_t i = 0; i < detections.size(); ++i)
        {
            if (suppressed[i]) continue;
            final_detections.push_back(detections[i]);
            for (size_t j = i + 1; j < detections.size(); ++j)
            {
                if (suppressed[j]) continue;
                if (detections[i].class_id != detections[j].class_id) continue;
                float iou = calculateIOU(detections[i], detections[j]);
                if (iou > iou_threshold) suppressed[j] = true;
            }
        }
        return final_detections;
    }
};

std::vector<YoloDetection> decodeYOLOv4Output(
        const float* output_data, int grid_size, int num_anchors, int num_classes, int stride,
        const std::vector<std::pair<float, float>>& anchors, float nms_threshold = 0.5f,
        float conf_threshold = 0.5f, int input_width = 416, int input_height = 416)
{
    std::vector<YoloDetection> detections;
    int num_predictions_per_anchor = 5 + num_classes; // tx, ty, tw, th, conf, classes
    for (int grid_y = 0; grid_y < grid_size; ++grid_y)
    {
        for (int grid_x = 0; grid_x < grid_size; ++grid_x)
        {
            for (int anchor_idx = 0; anchor_idx < num_anchors; ++anchor_idx)
            {
                int base_idx = (grid_y * grid_size * num_anchors * num_predictions_per_anchor) +
                               (grid_x * num_anchors * num_predictions_per_anchor) +
                               (anchor_idx * num_predictions_per_anchor);
                float tx = output_data[base_idx + 0], ty = output_data[base_idx + 1];
                float tw = output_data[base_idx + 2], th = output_data[base_idx + 3];
                float objectness = output_data[base_idx + 4];

                float sig_objectness = YoloDetection::sigmoid(objectness);
                float max_class_prob = 0.0f; int class_id = -1;
                for (int c = 0; c < num_classes; ++c)
                {
                    float class_score = output_data[base_idx + 5 + c];
                    float sig_class_score = YoloDetection::sigmoid(class_score);
                    if (sig_class_score > max_class_prob)
                    { max_class_prob = sig_class_score; class_id = c; }
                }

                // Check confidence
                float confidence = sig_objectness * max_class_prob;
                if (confidence < conf_threshold) continue;

                // Get coordinates
                float bx = (YoloDetection::sigmoid(tx) + grid_x) / grid_size;
                float by = (YoloDetection::sigmoid(ty) + grid_y) / grid_size;
                float bw = std::exp(tw) * anchors[anchor_idx].first / input_width;
                float bh = std::exp(th) * anchors[anchor_idx].second / input_height;
                float x_center = bx, y_center = by, box_width = bw, box_height = bh;
                float x = x_center - box_width / 2.0f; x = osg::maximum(0.0f, osg::minimum(1.0f, x));
                float y = y_center - box_height / 2.0f; y = osg::maximum(0.0f, osg::minimum(1.0f, y));
                box_width = osg::maximum(0.0f, osg::minimum(1.0f - x, box_width));
                box_height = osg::maximum(0.0f, osg::minimum(1.0f - y, box_height));
                detections.push_back(YoloDetection { x, y, box_width, box_height, confidence, class_id });
            }
        }
    }
    return YoloDetection::applyNMS(detections, nms_threshold);
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::updateOsgBinaryWrappers();
    bool gpuTextureMode = arguments.read("--gpu-texture");
    bool keepOpen = arguments.read("--keep-open");
    bool useCpu = arguments.read("--cpu");
    osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;

#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
    CUcontext cuContext = gpuTextureMode ? osgVerse::CudaAlgorithm::initializeContext(0) : NULL;
    if (gpuTextureMode && cuContext == NULL)
        std::cout << "Warning: failed to initialize GPU context for GPU texture input\n";
#endif

    // Create a drawer for displaying final result, if needed
    osg::ref_ptr<osgVerse::Drawer2D> drawer = new osgVerse::Drawer2D;
    drawer->allocateImage(512, 512, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    drawer->loadFont("default", MISC_DIR + "LXGWFasmartGothic.otf");
    drawer->start(false);
    drawer->fillBackground(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));

    // Create foreground / background geometries, if needed
    osg::ref_ptr<osg::Geometry> background = osg::createTexturedQuadGeometry(
        osg::Vec3(0.0f, 0.0f, 0.0f), osg::X_AXIS, osg::Y_AXIS, 0.0f, 1.0f, 1.0f, 0.0f);
    osg::ref_ptr<osg::Geometry> foreground = osg::createTexturedQuadGeometry(
        osg::Vec3(0.0f, 0.0f, 0.01f), osg::X_AXIS, osg::Y_AXIS, 0.0f, 1.0f, 1.0f, 0.0f);
    foreground->getOrCreateStateSet()->setMode(GL_BLEND, osg::StateAttribute::ON);
    foreground->getOrCreateStateSet()->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(background.get()); geode->addDrawable(foreground.get());
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
    geode->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
#endif

    // Load onnx model
    std::string modelName = BASE_DIR + "/misc/mnist-12.onnx";
    bool customModel = arguments.read("--model", modelName);

    osg::ref_ptr<osgVerse::OnnxInferencer> inferencer =
        new osgVerse::OnnxInferencer(osgVerse::StringAuxiliary::convertUTF8toUTF16(modelName),
                                     useCpu ? osgVerse::OnnxInferencer::CPU : osgVerse::OnnxInferencer::CUDA);
    std::vector<std::string> inNames = inferencer->getModelLayerNames(true);
    std::cout << modelName << ": " << inferencer->getModelDescription();
    if (inNames.empty()) { std::cout << "Error: empty inputs?\n"; return 1; }

    std::string inputName = inNames.front();
    struct GpuTextureInputData
    {
        osg::ref_ptr<osgVerse::ExternalTexture2D> texture;
        osg::ref_ptr<osgVerse::GpuResourceReaderBase> reader;
        std::string inputName;
        osgVerse::OnnxInferencer::FinishedCallback callback;
        const float* mean; const float* std;
        int width, height;
        bool asBGR, flipY;
        GpuTextureInputData() : mean(NULL), std(NULL), width(0), height(0), asBGR(true), flipY(false) {}
    } gpuInput;
    auto setupGpuTextureInput = [&](osg::Image* image, const std::string& inName,
                                    osgVerse::OnnxInferencer::FinishedCallback callback,
                                    bool asBGR = true, const float* mean = NULL, const float* std = NULL,
                                    bool flipY = false) -> bool
    {
        if (!image || !image->valid())
        {
            std::cout << "GPU texture input: invalid test image\n"; return false;
        }
#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
        if (cuContext == NULL)
        {
            std::cout << "GPU texture input: GPU context is unavailable\n"; return false;
        }
        osg::ref_ptr<osg::Image> uploadImage = image;
        if (image->getOrigin() == osg::Image::BOTTOM_LEFT)
        {
            uploadImage = new osg::Image(*image, osg::CopyOp::DEEP_COPY_ALL);
            uploadImage->flipVertical();
        }
        gpuInput.reader = new osgVerse::GpuResourceReaderBase(cuContext);
        gpuInput.texture = new osgVerse::ExternalTexture2D;
        gpuInput.texture->setResourceReader(gpuInput.reader.get());
        gpuInput.texture->setDefaultTestImage(uploadImage.get());  // also converts to RGBA8 if needed
        gpuInput.texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        gpuInput.texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        gpuInput.inputName = inName; gpuInput.callback = callback;
        gpuInput.asBGR = asBGR; gpuInput.mean = mean; gpuInput.std = std; gpuInput.flipY = flipY;
        gpuInput.width = image->s(); gpuInput.height = image->t();

        // Render the ExternalTexture2D once so its TextureObject (GL id) is created
        osg::ref_ptr<osg::Geometry> quad = osg::createTexturedQuadGeometry(
            osg::Vec3(), osg::X_AXIS, osg::Y_AXIS, 0.0f, 1.0f, 1.0f, 0.0f);
        quad->getOrCreateStateSet()->setTextureAttributeAndModes(0, gpuInput.texture.get());
        osg::ref_ptr<osg::Geode> textureGeode = new osg::Geode;
        textureGeode->addDrawable(quad.get()); root->addChild(textureGeode.get());
        std::cout << "GPU texture input: prepared " << gpuInput.width << "x" << gpuInput.height
                  << " test texture\n";
        return true;
#else
        (void)inName; (void)callback;
        std::cout << "GPU texture input requires a CUDA or MUSA build (VERSE_WITH_CUDA / VERSE_WITH_MUSA)\n";
        return false;
#endif
    };
    if (arguments.read("--mobilenet"))
    {
        // https://github.com/onnx/models/tree/main/validated/vision/classification/mobilenet
        /* MoileNetv2 model (object detection from an image):
           -  IN: input/Float/-1/3/224/224 => dynamic batch / RGB image (3-comp) / 224x224 size
           - OUT: output/Float/-1/1000 => dynamic batch / 1000 classes
        */
        std::string inputFile; if (!arguments.read("--image", inputFile)) return 1;
        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(inputFile);
        osgVerse::OnnxInferencer::FinishedCallback finished = [&inferencer](size_t numOutputs, bool success)
        {
            if (!success) std::cout << "Failed to run task\n"; else std::cout << "Results (outputs = " << numOutputs;
            std::vector<float> values; inferencer->getOutput(values); std::cout << ", size0 = " << values.size() << "): ";
            std::vector<float> probabilities = osgVerse::OnnxInferencer::computeSoftmax(values);

            // Check result at https://github.com/onnx/models/blob/main/validated/vision/classification/synset.txt
            std::vector<float>::iterator it = std::max_element(probabilities.begin(), probabilities.end());
            std::cout << "Maximum index " << (it - probabilities.begin()) + 1 << ", Confidence = " << *it << "\n";
        };
        if (gpuTextureMode)
        {
            if (!setupGpuTextureInput(image.get(), inputName, finished)) return 1;
        }
        else
        {
            image = osgVerse::OnnxInferencer::convertImage(
                image.get(), inferencer->getModelDataType(true, inputName), inferencer->getModelShapes(true, inputName));
            inferencer->addInput(std::vector<osg::Image*>{ image.get() }, inputName);
            inferencer->run(finished);
        }
    }
    else if (arguments.read("--yolo4"))
    {
        // https://github.com/onnx/models/blob/main/validated/vision/object_detection_segmentation/yolov4
        /* YOLOv4 model (object detection from an image):
           -  IN: input_1:0/Float/-1/416/416/3 => dynamic batch / 416x416 size / RGB image (3-comp)
           - OUT: Identity:0/Float/-1/-1/-1/3/85 => dynamic batch / dynamic size / 3 anchor boxes /
                                                    85 values (4 for rect, 1 for confidence, 80 for classes)
                  Identity_1:0/Float/-1/-1/-1/3/85 => same
                  Identity_2:0/Float/-1/-1/-1/3/85 => same
        */
        std::string inputFile; if (!arguments.read("--image", inputFile)) return 1;
        inferencer->setModelDataLayout(true, inputName, osgVerse::OnnxInferencer::ImageNHWC);

        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(inputFile);
        osgVerse::OnnxInferencer::FinishedCallback finished = [&drawer, &inferencer](size_t numOutputs, bool success)
        {
            if (!success) std::cout << "Failed to run task\n"; else std::cout << "Results (outputs = " << numOutputs;
            std::vector<float> values; inferencer->getOutput(values); std::cout << ", size0 = " << values.size() << ")\n";

            std::vector<std::pair<float, float>> anchors;
            anchors.push_back(std::pair<float, float>(12, 16));
            anchors.push_back(std::pair<float, float>(19, 36));
            anchors.push_back(std::pair<float, float>(40, 28));

            // Size of output 'Identity' (batch * grid_x * grid_y * anchor_boxes * classes)
            // It should be 689520 here: 1 * (416/8) * (416/8) * 3 * 80
            std::vector<YoloDetection> detections = decodeYOLOv4Output(values.data(), 52, 3, 80, 8, anchors, 0.5f, 0.4f);

            // Check result at https://github.com/hunglc007/tensorflow-yolov4-tflite/blob/master/data/classes/coco.names
            osgVerse::Drawer2D::StyleData style1(osg::Vec4(1.0f, 0.0f, 0.0f, 1.0f));
            osgVerse::Drawer2D::StyleData style2(osg::Vec4(0.0f, 1.0f, 1.0f, 1.0f), true);
            for (size_t i = 0; i < detections.size(); ++i)
            {
                const YoloDetection& d = detections[i];
                drawer->drawRectangle(osg::Vec4(d.x, d.y, d.w, d.h) * drawer->s(), 0.0f, 0.0f, style1);
                drawer->drawUtf8Text(osg::Vec2(d.x, d.y) * drawer->s(), 30.0f, std::to_string(d.class_id + 1), "", style2);
            }
            drawer->finish();
        };
        if (gpuTextureMode)
        {
            if (!setupGpuTextureInput(image.get(), inputName, finished)) return 1;
        }
        else
        {
            image = osgVerse::OnnxInferencer::convertImage(
                image.get(), inferencer->getModelDataType(true, inputName),
                inferencer->getModelShapes(true, inputName), osgVerse::OnnxInferencer::ImageNHWC);
            inferencer->addInput(std::vector<osg::Image*>{ image.get() }, inputName);
            inferencer->run(finished);
        }

        // Show detection results in scene graph
        background->getOrCreateStateSet()->setTextureAttributeAndModes(0, osgVerse::createTexture2D(image.get()));
        foreground->getOrCreateStateSet()->setTextureAttributeAndModes(0, osgVerse::createTexture2D(drawer.get()));
        root->setMatrix(osg::Matrix::rotate(osg::PI_2, osg::X_AXIS)); root->addChild(geode.get());
    }
    else if (arguments.read("--upscale"))
    {
        // https://github.com/onnx/models/blob/main/validated/vision/super_resolution/sub_pixel_cnn_2016
        /* Super Resolution (upscale an input image):
           -  IN: input/Float/-1/1/224/224 => dynamic batch / gray image (1-comp) / 224x224 size
           - OUT: output/Float/-1/1/672/672 => dynamic batch / gray image (1-comp) / 672x672 size
        */

        // TODO
    }
    else if (arguments.read("--ultraface"))
    {
        // https://github.com/onnx/models/blob/main/validated/vision/body_analysis/ultraface
        /* UltraFace (face detection from an input image):
           -  IN: input/Float/1/3/480/640 => one batch / RGB image (3-comp) / 640x480 size
           - OUT: scores/Float/1/17640/2 => one batch / 17640 ancher boxes / 2 confidence values (yes/no)
                  boxes/Float/1/17640/4 => one batch / 17640 ancher boxes / 4 coordinates (x/y/w/h)
        */

        // TODO
    }
    else if (arguments.read("--depthanything"))
    {
        // https://github.com/fabio-sim/Depth-Anything-ONNX
        /* DepthAnything v2:
           -  IN: image/Float/-1/3/-1/-1 => dynamic batch / RGB image (3-comp) / dynamic resolution
           - OUT: depth/Float/-1/-1/-1 => dynamic batch / dynamic resolution
           - Dynamic Model Signature： H mod 14 == 0, W mod 14 == 0
        */
        std::string inputFile; if (!arguments.read("--image", inputFile)) return 1;
        std::string depthFile; bool saveDepth = arguments.read("--save-depth", depthFile);
        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(inputFile);

        int imgW = image->s(), imgH = image->t();
        if (!arguments.read("--resize", imgW, imgH)) osgVerse::DepthEstimator::findClosestImageSize(imgW, imgH, 14);
        if (imgW != image->s() || imgH != image->t()) image->scaleImage(imgW, imgH, 1);
        std::cout << "Input image size (optimized): " << imgW << "x" << imgH << "\n";

        static const float depthMean[3] = { 0.485f, 0.456f, 0.406f };
        static const float depthStd[3] = { 0.229f, 0.224f, 0.225f };
        static const char* depthVertSrc =
            "#version 120\n"
            "varying vec2 uv;\n"
            "void main() { uv = gl_MultiTexCoord0.st; gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex; }\n";
        static const char* depthFragSrc =
            "#version 120\n"
            "uniform sampler2D depthTexture;\n"
            "uniform float depthScale;\n"
            "uniform float depthBias;\n"
            "varying vec2 uv;\n"
            "void main() { float d = texture2D(depthTexture, uv).r;\n"
            "  gl_FragColor = vec4(vec3(clamp(d * depthScale + depthBias, 0.0, 1.0)), 1.0); }\n";
        osg::ref_ptr<osg::Program> depthProgram = new osg::Program;
        depthProgram->addShader(new osg::Shader(osg::Shader::VERTEX, depthVertSrc));
        depthProgram->addShader(new osg::Shader(osg::Shader::FRAGMENT, depthFragSrc));
        osg::ref_ptr<osg::Uniform> depthScale = new osg::Uniform("depthScale", 1.0f);
        osg::ref_ptr<osg::Uniform> depthBias = new osg::Uniform("depthBias", 0.0f);
        osg::StateSet* fgState = foreground->getOrCreateStateSet();
        fgState->setAttributeAndModes(depthProgram.get(), osg::StateAttribute::ON);
        fgState->addUniform(depthScale.get()); fgState->addUniform(depthBias.get());

        osgVerse::OnnxInferencer::FinishedCallback finished =
            [imgW, imgH, &foreground, &inferencer, saveDepth, depthFile, depthScale, depthBias]
            (size_t numOutputs, bool success)
        {
            if (!success) std::cout << "Failed to run task\n"; else std::cout << "Results (outputs = " << numOutputs;
            std::vector<float> values; inferencer->getOutput(values); std::cout << ", size0 = " << values.size() << ")\n";
            if (values.empty()) return;

            std::vector<float>::iterator it0 = std::min_element(values.begin(), values.end());
            std::vector<float>::iterator it1 = std::max_element(values.begin(), values.end());
            float minV = *it0, range = (*it1 - *it0);
            std::cout << "Depth raw range: [" << minV << ", " << *it1 << "]\n";
            if (range > 1e-6f) { depthScale->set(1.0f / range); depthBias->set(-minV / range); }

            // Keep raw depth in a float texture; the display shader normalizes it on GPU
            size_t pixels = (size_t)imgW * imgH, count = osg::minimum(values.size(), pixels);
            osg::ref_ptr<osg::Image> depth = new osg::Image;
            depth->allocateImage(imgW, imgH, 1, GL_RED, GL_FLOAT);
            depth->setInternalTextureFormat(GL_R32F);
            memset(depth->data(), 0, pixels * sizeof(float));
            memcpy(depth->data(), values.data(), count * sizeof(float));
            osg::ref_ptr<osg::Texture2D> depthTex = new osg::Texture2D;
            depthTex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
            depthTex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
            depthTex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
            depthTex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
            depthTex->setImage(depth.get());
            foreground->getOrCreateStateSet()->setTextureAttributeAndModes(0, depthTex.get(), osg::StateAttribute::ON);

            if (saveDepth)
            {
                osg::ref_ptr<osg::Image> depth8 = new osg::Image;
                depth8->allocateImage(imgW, imgH, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE);
                depth8->setInternalTextureFormat(GL_LUMINANCE8);
                unsigned char* ptr = depth8->data();
                for (size_t i = 0; i < count; ++i)
                    ptr[i] = (unsigned char)((values[i] - minV) * 255.0f / range);
                // PNG writer treats data row 0 as the bottom row, while model output row 0 is the image top
                osg::ref_ptr<osg::Image> flipped = new osg::Image(*depth8, osg::CopyOp::DEEP_COPY_ALL);
                flipped->flipVertical(); osgDB::writeImageFile(*flipped, depthFile);
            }
        };
        if (gpuTextureMode)
        {
            if (!setupGpuTextureInput(image.get(), inputName, finished, false, depthMean, depthStd)) return 1;
        }
        else
        {
            image = osgVerse::OnnxInferencer::convertImage(
                image.get(), inferencer->getModelDataType(true, inputName), inferencer->getModelShapes(true, inputName),
                osgVerse::OnnxInferencer::ImageNCHW, false, depthMean, depthStd);
            inferencer->addInput(std::vector<osg::Image*>{ image.get() }, inputName);
            std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
            inferencer->run(finished);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::cout << "Inference time: " << ms << " ms\n";
        }
        root->setMatrix(osg::Matrix::rotate(osg::PI_2, osg::X_AXIS)); root->addChild(geode.get());
    }
    else if (!customModel)
    {
        // https://github.com/onnx/models/blob/main/validated/vision/classification/mnist
        /* MNIST model (handwriting of 0 - 9 numbers):
           -  IN: Input3/Float/1/1/28/28 => one batch / gray image (1-comp) / 28x28 size
           - OUT: Plus214_Output_0/Float/1/10 => one batch / 10 confidence values (for each number)
        */
        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(BASE_DIR + "/misc/mnist_test.jpg");
        osgVerse::OnnxInferencer::FinishedCallback finished = [&inferencer](size_t numOutputs, bool success)
        {
            if (!success) std::cout << "Failed to run task\n"; else std::cout << "Results (outputs = " << numOutputs;
            std::vector<float> values; inferencer->getOutput(values); std::cout << ", size0 = " << values.size() << "): ";
            std::vector<float> probabilities = osgVerse::OnnxInferencer::computeSoftmax(values);

            std::vector<float>::iterator it = std::max_element(probabilities.begin(), probabilities.end());
            std::cout << "Maximum index " << (it - probabilities.begin()) + 1 << ", Confidence = " << *it << "\n";
        };
        if (gpuTextureMode)
        {
            if (!setupGpuTextureInput(image.get(), inputName, finished)) return 1;
        }
        else
        {
            image = osgVerse::OnnxInferencer::convertImage(
                image.get(), inferencer->getModelDataType(true, inputName), inferencer->getModelShapes(true, inputName));
            inferencer->addInput(std::vector<osg::Image*>{ image.get() }, inputName);
            inferencer->run(finished);
        }
    }

    if (root->getNumChildren() > 0)
    {
        osgViewer::Viewer viewer;
        viewer.addEventHandler(new osgViewer::StatsHandler);
        viewer.addEventHandler(new osgViewer::WindowSizeHandler);
        viewer.setCameraManipulator(new osgGA::TrackballManipulator);
        viewer.setSceneData(root.get());
        viewer.setUpViewInWindow(50, 50, 960, 600);
        if (gpuInput.texture.valid())
        {
            // Keep GL/CUDA contexts on the main thread so the texture id can be passed to CUDA interop
            viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);
            viewer.realize();
            osg::GraphicsContext* gc = viewer.getCamera()->getGraphicsContext();
            if (!gc) { std::cout << "GPU texture input: failed to realize GL context\n"; return 1; }
            viewer.frame();
            if (gc) gc->makeCurrent();
            const int contextID = (gc && gc->getState()) ? gc->getState()->getContextID() : 0;
            osg::Texture::TextureObject* texObj = gpuInput.texture->getTextureObject(contextID);
            const unsigned int textureId = texObj ? texObj->id() : 0;
            if (textureId == 0)
                std::cout << "GPU texture input: failed to create TextureObject\n";
            else
            {
                std::cout << "GPU texture input: TextureObject id = " << textureId
                          << " (" << gpuInput.width << "x" << gpuInput.height << ")\n";
                if (inferencer->addTextureInput(textureId, gpuInput.width, gpuInput.height, gpuInput.inputName,
                                                0, gpuInput.asBGR, gpuInput.mean, gpuInput.std, gpuInput.flipY))
                {
                    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
                    inferencer->run(gpuInput.callback);
                    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    std::cout << "GPU texture inference time: " << ms << " ms\n";
                }
                else
                    std::cout << "GPU texture input: failed to add texture to ONNX input\n";
            }
            if (!keepOpen)
            {
                gpuInput.texture->releaseGpuData();
#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
                if (cuContext) osgVerse::CudaAlgorithm::deinitializeContext(cuContext);
#endif
                return 0;
            }
        }
        int result = viewer.run();
        if (gpuInput.texture.valid()) gpuInput.texture->releaseGpuData();
#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
        if (cuContext) osgVerse::CudaAlgorithm::deinitializeContext(cuContext);
#endif
        return result;
    }
#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
    if (cuContext) osgVerse::CudaAlgorithm::deinitializeContext(cuContext);
#endif
    return 0;
}

#ifndef MANA_READERWRITER_LOADSCENE_GLTF_HPP
#define MANA_READERWRITER_LOADSCENE_GLTF_HPP

#include <osg/Array>
#include <osg/Texture2D>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <iterator>
#include <fstream>
#include <iostream>

#define TINYGLTF_USE_RAPIDJSON 1
#include "3rdparty/tiny_gltf.h"
#include "animation/PlayerAnimation.h"
#include "Export.h"

namespace osgDB { class Options; }

namespace osgVerse
{
    class LoaderGLTF;

    /** Callback for application-specific vertex attributes that are not part of
        glTF, 3D Tiles or 3D Gaussian Splatting (for example _WHEEL / _SLOT / _LAMP).
        Return true if the attribute was handled. Set it on osgDB::Options with
        setPluginData("CustomAttributeFunction", (void*)func). */
    typedef bool (*CustomAttributeFunc)(LoaderGLTF* loader, osg::Geometry* geom,
                                        const std::string& name,
                                        const tinygltf::Primitive& primitive,
                                        const tinygltf::Accessor& accessor);

    class LoaderGLTF : public osg::Referenced
    {
    public:
        // usingPBR: 0 - disabled, 1: enabled, 2: forced; skinning: false loads a static mesh
        // only (no PlayerAnimation / OZZ skinning data), which is what an auto-rigging pipeline
        // needs as input
        LoaderGLTF(std::istream& in, const std::string& d, bool isBinary, int usingPBR,
                   bool yUp = true, bool skinning = true,
                   const osgDB::Options* options = NULL);

        osg::Group* getRoot() { return _root.get(); }
        tinygltf::Model& getModelData() { return _modelDef; }

        /** Decode a scalar accessor (including KHR_mesh_quantization and
            EXT_meshopt_compression data) into per-vertex floats. Intended for use
            from a CustomAttributeFunc. */
        OSGVERSE_RW_EXPORT bool readScalarAttribute(const tinygltf::Accessor& accessor,
                                                    osg::FloatArray& values);

    protected:
        struct DeferredMeshData
        {
            osg::ref_ptr<osg::Geode> meshRoot;
            tinygltf::Mesh mesh; int meshIndex, skinIndex;
            DeferredMeshData() : meshIndex(-1), skinIndex(-1) {}
            DeferredMeshData(osg::Geode* g, tinygltf::Mesh& m, int i0, int i1)
                : meshRoot(g), mesh(m), meshIndex(i0), skinIndex(i1) {}
        };

        struct SkinningData
        {
            osg::ref_ptr<PlayerAnimation> player;
            osg::ref_ptr<osg::Geode> meshRoot;
            osg::ref_ptr<osg::Group> skeletonRoot;
            std::map<osg::Geometry*, PlayerAnimation::GeometryJointData> jointData;
            std::vector<osg::Geometry*> meshList; std::vector<int> joints;
            int skeletonBaseIndex, invBindPoseAccessor;
            SkinningData() : skeletonBaseIndex(-1), invBindPoseAccessor(-1) {}
        };

        struct VrmCharacterData
        {
            typedef std::pair<unsigned int, unsigned int> BlendshapeIndex;
            typedef std::pair<std::string, std::string> MaterialIndex;
            struct BlendshapeMaterial { std::vector<float> matValues; MaterialIndex property; };
            struct BlendshapeBind { BlendshapeIndex index; float weight; };
            struct BlendshapeSubdata
            { unsigned int preset; std::vector<BlendshapeMaterial> mats; std::vector<BlendshapeBind> binds; };
            std::map<std::string, BlendshapeSubdata> blendshapeMap;
            std::map<BlendshapeIndex, std::string> blendshapeIndices;
            std::map<MaterialIndex, std::string> blendshapeMatIndices;

            struct HumanoidSubdata
            {
                osg::Vec3 minV, maxV;
                unsigned int preset, node;
            };
            std::map<std::string, HumanoidSubdata> humanoidMap;
            std::map<unsigned int, std::string> humanoidIndices;
        };

        virtual ~LoaderGLTF() {}
        osg::Node* createNode(int id, tinygltf::Node& node);
        osg::Texture* createTexture(const std::string& name, tinygltf::Texture& tex);
        osg::ref_ptr<osg::Geometry> createFromExtGaussianSplattingSPZ2(const std::string& name, int bufferViewID);
        /** Decode one EXT_meshopt_compression bufferView; returns decoded bytes (or empty if no extension) */
        const std::vector<unsigned char>& decodeMeshoptBufferView(int bufferViewID);

        bool createMesh(osg::Geode* geode, tinygltf::Mesh& mesh, int meshIndex, int skinIndex);
        /** Apply EXT_mesh_gpu_instancing: read TRANSLATION/ROTATION/SCALE accessors into
            vertex attrib slots 4/5/7 (aliased by Program), set divisor + instance count.
            Returns the number of instances (0 = not an instanced primitive / failure). */
        int applyMeshInstancing(osg::Geometry* geom, osg::PrimitiveSet* p,
                                const tinygltf::Primitive& primitive);
        void createMaterial(osg::StateSet* ss, tinygltf::Material mat);
        void createInvBindMatrices(SkinningData& sd, const std::vector<osg::Transform*>& bones,
                                   const osg::Matrix& toCharacter);
        void createAnimationSampler(PlayerAnimation::AnimationData& anim, const std::string& p,
                                    tinygltf::Accessor& in, tinygltf::Accessor& out);
        void createBlendshapeData(osg::Geometry* geom, std::map<std::string, int>& target);
        void applyBlendshapeWeights(osg::Geode* geode, const std::vector<double>& weights,
                                    const tinygltf::Value& targetNames);

        bool getAttributeBuffer(const std::string& name, const tinygltf::Accessor& accessor,
                                const unsigned char*& bufferData, size_t& offset,
                                size_t& stride, int& size, int& compSize, int& compNum);
        inline void copyBufferData(void* dst, const void* src, size_t size,
                                   size_t stride, size_t count)
        {
            if (stride > 0 && count > 0)
            {
                size_t elemSize = size / count;
                for (size_t i = 0; i < count; ++i)
                    memcpy((char*)dst + i * elemSize, (const char*)src + i * stride, elemSize);
            }
            else
                memcpy(dst, src, size);
        }

        std::map<int, std::vector<unsigned char>> _meshoptDecodedViews;
        std::map<std::pair<int, int>, osg::observer_ptr<osg::Image>> _ormImageMap;
        std::map<int, osg::observer_ptr<osg::Image>> _imageMap;
        std::map<int, osg::Node*> _nodeCreationMap;
        std::map<int, osg::ref_ptr<osg::StateSet>> _materialsMap;
        std::vector<DeferredMeshData> _deferredMeshList;
        std::vector<SkinningData> _skinningDataList;
        osg::ref_ptr<osg::MatrixTransform> _root;
        VrmCharacterData _vrmCharacterData;
        tinygltf::Model _modelDef;
        std::string _workingDir;
        CustomAttributeFunc _customAttributeFunc;
        int _usingMaterialPBR; bool _3dtilesFormat; bool _enableSkinning;
    };

    OSGVERSE_RW_EXPORT osg::ref_ptr<osg::Group> loadGltf(
        const std::string& file, bool isBinary, int usingPBR, bool yUp = true, bool skinning = true,
        const osgDB::Options* options = NULL);
    OSGVERSE_RW_EXPORT osg::ref_ptr<osg::Group> loadGltf2(
        std::istream& in, const std::string& dir, bool isBinary, int usingPBR,
        bool yUp = true, bool skinning = true, const osgDB::Options* options = NULL);
}

#endif

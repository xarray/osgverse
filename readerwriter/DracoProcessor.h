#ifndef MANA_READERWRITER_DRACOPROCESSOR_HPP
#define MANA_READERWRITER_DRACOPROCESSOR_HPP

#include <osg/Transform>
#include <osg/Geometry>
#include <osgDB/ReaderWriter>
#include "Export.h"

namespace osgVerse
{
    class OSGVERSE_RW_EXPORT MeshOptimizer : public osg::Referenced
    {
    public:
        /** Attribute kinds stored in the meshopt container, in encoding order */
        enum AttributeKind { POSITION = 0, NORMAL = 1, COLOR = 2, TEXCOORD = 3 };
        /** Decoding filters as defined by EXT_meshopt_compression */
        enum Filter { FILTER_NONE = 0, FILTER_OCTAHEDRAL = 1, FILTER_QUATERNION = 2,
                      FILTER_EXPONENTIAL = 3, FILTER_COLOR = 4 };

        MeshOptimizer() : _encodeLevel(2), _encodeVersion(-1), _encodeTangents(false)
        {}

        /** Encode a geometry into a self-contained meshopt container (attributes + triangle list) */
        bool encodeData(std::ostream& out, osg::Geometry* geom);
        /** Decode the meshopt container and replace the geometry's arrays and primitive sets.
            This is the CPU-side equivalent of EXT_meshopt_compression decoding. */
        bool decodeData(std::istream& in, osg::Geometry* geom);
        osg::Geometry* decodeData(std::istream& in);
        bool optimize(osg::Geometry* geom);

        void setEncodeLevel(int lv) { _encodeLevel = lv; }
        int getEncodeLevel() const { return _encodeLevel; }
        void setEncodeVersion(int v) { _encodeVersion = v; }
        int getEncodeVersion() const { return _encodeVersion; }

        /** Include vertex attribute 6 (per-vertex Vec4 tangent) as an optional MOT1 trailer.
            Disabled by default: output stays byte-compatible with older readers; when enabled,
            old readers still decode the geometry and ignore the trailing tangent block. */
        void setEncodeTangents(bool enabled) { _encodeTangents = enabled; }
        bool getEncodeTangents() const { return _encodeTangents; }

        /** Low-level decode of one "attributes" block (length-prefixed), EXT_meshopt_compression style */
        static bool decodeVertexBuffer(std::istream& in, void* dst, size_t count, size_t stride, Filter filter);
        static bool decodeVertexBuffer(const unsigned char* src, size_t srcSize, void* dst,
                                       size_t count, size_t stride, Filter filter = FILTER_NONE);
        /** Low-level decode of one "indices"/"triangles" block (length-prefixed) */
        static bool decodeIndexBuffer(std::istream& in, unsigned int* dst, size_t count, bool sequence = false);
        static bool decodeIndexBuffer(const unsigned char* src, size_t srcSize, unsigned int* dst,
                                      size_t count, bool sequence = false);
        /** Low-level encode helpers producing the same length-prefixed blocks */
        static bool encodeVertexBuffer(std::ostream& out, const void* src, size_t count, size_t stride,
                                       int level = 2, int version = -1);
        static bool encodeIndexBuffer(std::ostream& out, const unsigned int* src, size_t count, bool sequence = false);

    protected:
        int _encodeLevel, _encodeVersion;
        bool _encodeTangents;

        struct Cluster
        {
            std::vector<unsigned int> indices;
            osg::BoundingSpheref self, parent;
            float selfError, parentError;
        };

        std::vector<Cluster> clusterize(osg::Geometry* geom, const std::vector<unsigned int>& indices,
                                        size_t kClusterSize = 128, int kMetisSlop = 2);
        std::vector<std::vector<int>> partition(const std::vector<Cluster>& clusters,
                                                const std::vector<int>& pending,
                                                const std::vector<int>& remap, size_t kGroupSize = 8);
    };

    class OSGVERSE_RW_EXPORT DracoProcessor : public osg::Referenced
    {
    public:
        DracoProcessor()
        {
            _posQuantizationBits = 24;
            _uvQuantizationBits = 16;
            _normalQuantizationBits = 8;
            _compressionLevel = 7;
            _encodeTangents = false;
        }

        void setPosQuantizationBits(int bits) { _posQuantizationBits = bits; }
        void setUvQuantizationBits(int bits) { _uvQuantizationBits = bits; }
        void setNormalQuantizationBits(int bits) { _normalQuantizationBits = bits; }
        void setCompressionLevel(int lv) { _compressionLevel = lv; }

        /** Include vertex attribute 6 (per-vertex Vec4 tangent) as a Draco GENERIC attribute.
            Disabled by default; lossless (no tangent quantization) and old decoders still
            decode the mesh (they simply ignore the unnamed generic attribute). */
        void setEncodeTangents(bool enabled) { _encodeTangents = enabled; }
        bool getEncodeTangents() const { return _encodeTangents; }

        int getPosQuantizationBits() const { return _posQuantizationBits; }
        int getUvQuantizationBits() const { return _uvQuantizationBits; }
        int getNormalQuantizationBits() const { return _normalQuantizationBits; }
        int getCompressionLevel() const { return _compressionLevel; }

        osg::Geometry* decodeDracoData(std::istream& in);
        bool decodeDracoData(std::istream& in, osg::Geometry* geom);
        bool encodeDracoData(std::ostream& out, osg::Geometry* geom);

    protected:
        int _posQuantizationBits, _uvQuantizationBits;
        int _normalQuantizationBits, _compressionLevel;
        bool _encodeTangents;
    };

    class OSGVERSE_RW_EXPORT DracoGeometry : public osg::Geometry
    {
    public:
        DracoGeometry();
        DracoGeometry(const DracoGeometry& copy,
                    const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        DracoGeometry(const osg::Geometry& copy,
                    const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, DracoGeometry)
    };

    class OSGVERSE_RW_EXPORT MeshOptGeometry : public osg::Geometry
    {
    public:
        MeshOptGeometry();
        MeshOptGeometry(const MeshOptGeometry& copy,
                        const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        MeshOptGeometry(const osg::Geometry& copy,
                        const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, MeshOptGeometry)
    };
}

#endif

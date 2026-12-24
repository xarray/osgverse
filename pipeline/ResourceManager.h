#ifndef MANA_PP_RESOURCE_MANAGER_HPP
#define MANA_PP_RESOURCE_MANAGER_HPP

#include <osg/Image>
#include <osg/Geometry>
#include <osg/Program>
#include <osg/StateAttribute>
#include <osg/Texture>
#include <osg/Object>
#include <osg/observer_ptr>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace osgVerse
{

    /** Global resource data manager.
        Resources are observed (osg::observer_ptr) instead of owned: the scene graph or the
        caller keeps them alive, and entries whose resources have been released are removed
        lazily (or explicitly with pruneExpired()). This lets paged scenes release textures,
        buffers and shaders as soon as their tiles are unloaded.
        The singleton instance is kept in the osgDB::ObjectCache (a non-expiring entry), which
        is shared by all DLLs/executables, so the ReaderWriter callbacks and applications use
        the same instance even though osgVersePipeline itself is a static library. */
    class ResourceManager : public osg::Object
    {
    public:
        virtual osg::Object* cloneType() const { return NULL; }
        virtual osg::Object* clone(const osg::CopyOp&) const { return NULL; }
        virtual const char* libraryName() const { return "osgVerse"; }
        virtual const char* className() const { return "ResourceManager"; }

        enum Type { UNDEFINED = 0, IMAGE, BUFFER, SHADER, TEXTURE };
        enum ShareOption
        {
            SHARE_NONE = 0,
            SHARE_IMAGES = 0x1,
            SHARE_TEXTURES = 0x2,
            SHARE_BUFFERS = 0x4,
            SHARE_SHADERS = 0x8,
            SHARE_ALL = SHARE_IMAGES | SHARE_TEXTURES | SHARE_BUFFERS | SHARE_SHADERS
        };

        static ResourceManager* instance();

        /** Set the sharing mask (ShareOption bit flags) of a scene graph node, similar to
            Pipeline::setPipelineMask(). Nodes without a sharing mask do not take part in
            resource sharing. flags follows the osg::StateAttribute convention:
            ON applies the mask to the node and its children (inherited),
            OFF disables sharing for the node and its children,
            OVERRIDE forces the parent's mask/flags onto children unless a child is PROTECTED. */
        static void setSharingMask(osg::Object& node, unsigned int mask,
                                   unsigned int flags = osg::StateAttribute::ON);
        static unsigned int getSharingMask(osg::Object& node);
        static unsigned int getSharingMaskFlags(osg::Object& node);

        /** Check a new image and return the shared one if already exists in manager.
            Images are first matched by fileName (fast path, with image layout/metadata
            verification) and then by a metadata+content hash. */
        osg::Image* shareImage(osg::Image* image, bool addIfNotShared = true);

        /** Check a new buffer data and return the shared one if already exists in manager.
            The hash includes array/primitive metadata so buffers of different types or
            bindings are never merged. */
        osg::BufferData* shareBuffer(osg::BufferData* buffer, bool addIfNotShared = true);

        /** Check a new shader and return the shared one if already exists in manager.
            The shader type (vertex/fragment/...) is part of the hash. */
        osg::Shader* shareShader(osg::Shader* shader, bool addIfNotShared = true);

        /** Check a new texture and return the shared one if already exists in manager.
            Texture parameters and all referenced images are part of the identity, so two
            textures are only merged when they would render identically. Sharing the
            osg::Texture object also shares its OpenGL texture object. */
        osg::Texture* shareTexture(osg::Texture* texture, bool addIfNotShared = true);

        /** Traverse a scene graph and replace duplicate resources in place.
            SHARE_IMAGES   : share images referenced by textures;
            SHARE_TEXTURES : share osg::Texture objects in StateSets (their images are shared
                             as well when SHARE_IMAGES is combined);
            SHARE_BUFFERS  : share geometry arrays and index buffers;
            SHARE_SHADERS  : share shaders inside osg::Program attributes.
            Only nodes with an effective sharing mask (setSharingMask() or inherited from an
            ancestor) are processed; the effective mask is intersected with 'options'. Nodes
            without a mask are left untouched, which avoids hashing every texture of large
            scenes loaded through globalInitialize()'s SharingTextures hook. */
        void shareNodeResources(osg::Node& node, unsigned int options = SHARE_ALL);

        /** Share the resources of one StateSet (textures/programs), can be called directly
            for StateSets not attached to a node. */
        void shareStateSet(osg::StateSet& stateset, unsigned int options = SHARE_ALL);

        /** Drop observer entries whose resources have been released. */
        void pruneExpired();

        typedef std::map<unsigned long long, osg::observer_ptr<osg::Image>> ImageMap;
        typedef std::map<unsigned long long, osg::observer_ptr<osg::BufferData>> BufferMap;
        typedef std::map<unsigned long long, osg::observer_ptr<osg::Shader>> ShaderMap;
        typedef std::map<unsigned long long, osg::observer_ptr<osg::Texture>> TextureMap;

        ImageMap& getImages() { return _images; }
        BufferMap& getBuffers() { return _buffers; }
        ShaderMap& getShaders() { return _shaders; }
        TextureMap& getTextures() { return _textures; }

        std::vector<osg::Image*> getImages(const std::string& name) const;
        std::vector<osg::BufferData*> getBuffers(const std::string& name) const;
        std::vector<osg::Shader*> getShaders(const std::string& name) const;
        std::vector<osg::Texture*> getTextures(const std::string& name) const;

        osg::Image* getImage(const std::string& name) const
        { std::vector<osg::Image*> v = getImages(name); return v.empty() ? NULL : v.front(); }
        osg::BufferData* getBuffer(const std::string& name) const
        { std::vector<osg::BufferData*> v = getBuffers(name); return v.empty() ? NULL : v.front(); }
        osg::Shader* getShader(const std::string& name) const
        { std::vector<osg::Shader*> v = getShaders(name); return v.empty() ? NULL : v.front(); }
        osg::Texture* getTexture(const std::string& name) const
        { std::vector<osg::Texture*> v = getTextures(name); return v.empty() ? NULL : v.front(); }

        typedef std::pair<Type, std::string> TypeAndName;
        typedef std::set<unsigned long long> HashSet;
        std::map<TypeAndName, HashSet>& getNameMap() { return _nameMap; }

    protected:
        ResourceManager();
        virtual ~ResourceManager();

        typedef std::pair<Type, unsigned long long> TypeAndHash;
        void pruneExpiredLocked();
        void eraseResourceLocked(Type type, unsigned long long hash);
        void addNameLocked(Type type, const std::string& name, unsigned long long hash);
        void removeHashNamesLocked(Type type, unsigned long long hash);
        void noteInsertionLocked();

        mutable std::recursive_mutex _mutex;
        ImageMap _images;
        BufferMap _buffers;
        ShaderMap _shaders;
        TextureMap _textures;
        std::map<TypeAndName, HashSet> _nameMap;
        std::map<TypeAndHash, std::set<std::string>> _hashNames;
        unsigned int _addedSincePrune;
    };
}

#endif

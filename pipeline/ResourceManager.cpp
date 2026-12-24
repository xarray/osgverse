#include "Utilities.h"
#include "ResourceManager.h"
#include <osg/StateSet>
#include <osg/Array>
#include <osg/PrimitiveSet>
#include <osg/Version>
#include <osgDB/Registry>
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
#include <osgDB/ObjectCache>
#endif
#include <cfloat>
#include <algorithm>
using namespace osgVerse;

namespace
{
    bool isSameImageLayout(const osg::Image& a, const osg::Image& b)
    {
        return a.s() == b.s() && a.t() == b.t() && a.r() == b.r() &&
               a.getPixelFormat() == b.getPixelFormat() && a.getDataType() == b.getDataType() &&
               a.getInternalTextureFormat() == b.getInternalTextureFormat() &&
               a.getNumMipmapLevels() == b.getNumMipmapLevels() &&
               a.getTotalDataSize() == b.getTotalDataSize();
    }

    std::string getTextureName(const osg::Texture* texture)
    {
        if (!texture) return std::string();
        for (unsigned int i = 0; i < texture->getNumImages(); ++i)
        {
            const osg::Image* image = texture->getImage(i);
            if (image && !image->getFileName().empty()) return image->getFileName();
        }
        // Only a real source image file name identifies the texture content. The texture's own
        // name is not unique (e.g. procedurally combined ORM maps all share one generated name)
        // and must not take the fast path, otherwise different images with the same layout would
        // be merged without comparing their pixels.
        return std::string();
    }

    osg::Array* shareArray(ResourceManager* res, osg::Array* array)
    {
        if (!res || !array) return NULL;
        osg::BufferData* buffer = res->shareBuffer(array, true);
        return buffer ? buffer->asArray() : NULL;
    }

    struct ResourceSharingVisitor : public osg::NodeVisitor
    {
        ResourceSharingVisitor(ResourceManager* r, unsigned int opt)
            : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), res(r), options(opt),
              _currentMask(ResourceManager::SHARE_NONE), _currentFlags(0) {}

        virtual void apply(osg::Node& node)
        {
            unsigned int prevMask = _currentMask, prevFlags = _currentFlags;
            bool pushed = false;

            unsigned int nodeMask = ResourceManager::SHARE_NONE, nodeFlags = osg::StateAttribute::ON;
            bool hasMask = false;
            if (node.getUserDataContainer() != NULL)
            {
                hasMask = node.getUserValue("SharingMask", nodeMask);
                if (hasMask && !node.getUserValue("SharingFlags", nodeFlags))
                    nodeFlags = osg::StateAttribute::ON;
            }
            if (hasMask)
            {
                if ((_currentFlags & osg::StateAttribute::OVERRIDE) != 0 &&
                    (nodeFlags & osg::StateAttribute::PROTECTED) == 0)
                {   // Parent's OVERRIDE mask replaces the child's own settings
                    nodeMask = _currentMask; nodeFlags = _currentFlags;
                }
                if (nodeFlags & osg::StateAttribute::ON)
                {
                    _currentMask = nodeMask; _currentFlags = nodeFlags; pushed = true;
                }
                else if ((nodeFlags & osg::StateAttribute::INHERIT) == 0)
                {   // OFF (0) disables sharing for this node and its children
                    _currentMask = ResourceManager::SHARE_NONE; _currentFlags = nodeFlags; pushed = true;
                }
            }

            unsigned int shareOptions = options & _currentMask;
            if (shareOptions != 0)
            {
                osg::StateSet* ss = node.getStateSet();
                std::map<osg::StateSet*, unsigned int>::iterator it = _visitedStateSets.find(ss);
                unsigned int done = (ss && it != _visitedStateSets.end()) ? it->second : 0;
                if (ss && (done & shareOptions) != shareOptions)
                {
                    res->shareStateSet(*ss, shareOptions);
                    _visitedStateSets[ss] = done | shareOptions;
                }

#if OSG_VERSION_GREATER_THAN(3, 3, 0)
                osg::Geometry* geom = node.asGeometry();
                if (geom && (shareOptions & ResourceManager::SHARE_BUFFERS) &&
                    _visitedGeometries.insert(geom).second)
                    shareGeometryBuffers(geom);
#else
                // osg::Drawable is not an osg::Node before OSG 3.4: collect via the Geode
                osg::Geode* geode = node.asGeode();
                if (geode && (shareOptions & ResourceManager::SHARE_BUFFERS))
                {
                    for (unsigned int i = 0; i < geode->getNumDrawables(); ++i)
                    {
                        osg::Geometry* geom = geode->getDrawable(i) ? geode->getDrawable(i)->asGeometry() : NULL;
                        if (geom && _visitedGeometries.insert(geom).second)
                            shareGeometryBuffers(geom);
                    }
                }
#endif
            }

            traverse(node);
            if (pushed) { _currentMask = prevMask; _currentFlags = prevFlags; }
        }

        void shareGeometryBuffers(osg::Geometry* geom)
        {
            osg::Array* old = geom->getVertexArray();
            if (old)
            {
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setVertexArray(shared);
            }
            old = geom->getNormalArray();
            if (old)
            {
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setNormalArray(shared, old->getBinding());
            }
            old = geom->getColorArray();
            if (old)
            {
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setColorArray(shared, old->getBinding());
            }
            old = geom->getSecondaryColorArray();
            if (old)
            {
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setSecondaryColorArray(shared, old->getBinding());
            }
            old = geom->getFogCoordArray();
            if (old)
            {
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setFogCoordArray(shared, old->getBinding());
            }
            for (unsigned int i = 0; i < geom->getNumTexCoordArrays(); ++i)
            {
                old = geom->getTexCoordArray(i);
                if (!old) continue;
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setTexCoordArray(i, shared, old->getBinding());
            }
            for (unsigned int i = 0; i < geom->getNumVertexAttribArrays(); ++i)
            {
                old = geom->getVertexAttribArray(i);
                if (!old) continue;
                osg::Array* shared = shareArray(res, old);
                if (shared && shared != old) geom->setVertexAttribArray(i, shared, old->getBinding());
            }
            osg::Geometry::PrimitiveSetList& primitives = geom->getPrimitiveSetList();
            for (unsigned int i = 0; i < (unsigned int)primitives.size(); ++i)
            {
                osg::PrimitiveSet* ps = primitives[i].get();
                if (!ps) continue;
                osg::BufferData* bd = res->shareBuffer(ps, true);
                osg::PrimitiveSet* shared = bd ? bd->asPrimitiveSet() : NULL;
                if (shared && shared != ps) geom->setPrimitiveSet(i, shared);
            }
        }

        ResourceManager* res;
        unsigned int options;
        unsigned int _currentMask, _currentFlags;
        std::map<osg::StateSet*, unsigned int> _visitedStateSets;
        std::set<osg::Geometry*> _visitedGeometries;
    };
}

void ResourceManager::setSharingMask(osg::Object& node, unsigned int mask, unsigned int flags)
{
    if (node.getUserDataContainer() != NULL)
    {
        osg::DefaultUserDataContainer* defUdc =
            dynamic_cast<osg::DefaultUserDataContainer*>(node.getUserDataContainer());
        if (!defUdc)
        {
            OSG_NOTICE << "The node already has a user-define data container '"
                       << node.getUserDataContainer()->className()
                       << "' before setting sharing mask, which may cause overwriting problems. "
                       << "Consider a better way to handle user values!" << std::endl;
        }
    }
    node.setUserValue("SharingMask", mask);
    node.setUserValue("SharingFlags", flags);
}

unsigned int ResourceManager::getSharingMask(osg::Object& node)
{
    unsigned int mask = SHARE_NONE;
    if (node.getUserDataContainer() != NULL) node.getUserValue("SharingMask", mask);
    return mask;
}

unsigned int ResourceManager::getSharingMaskFlags(osg::Object& node)
{
    unsigned int flags = 0;
    if (node.getUserDataContainer() != NULL) node.getUserValue("SharingFlags", flags);
    return flags;
}

ResourceManager* ResourceManager::instance()
{
    // osgVersePipeline is a static library linked into both the ReaderWriter DLL and the
    // application. A plain function-local static would produce one manager per module;
    // keep one osg::Object (the manager derives from osg::Object for this) in the
    // osgDB::Registry object cache, which is shared through the osgDB DLL, and hold a
    // module-local reference so the entry stays alive while the module is loaded.
    static osg::observer_ptr<osg::Object> s_manager;
    static osg::ref_ptr<osg::Object> s_fallback;
    osg::Object* cached = s_manager.get();
    if (cached) return static_cast<ResourceManager*>(cached);

    osgDB::Registry* registry = osgDB::Registry::instance();
#if OSG_VERSION_GREATER_THAN(3, 3, 0)
    osgDB::ObjectCache* cache = registry ? registry->getObjectCache() : NULL;
    osg::ref_ptr<osg::Object> obj = cache ? cache->getRefFromObjectCache("osgVerse.ResourceManager") : NULL;
    if (!obj.valid())
    {
        if (!cache && s_fallback.valid())
            obj = s_fallback;
        else
        {
            obj = new ResourceManager;
            if (cache) cache->addEntryToObjectCache("osgVerse.ResourceManager", obj.get(), DBL_MAX);
            else s_fallback = obj;
        }
    }
#else
    osg::ref_ptr<osg::Object> obj = registry ? registry->getRefFromObjectCache("osgVerse.ResourceManager") : NULL;
    if (!obj.valid())
    {
        if (!registry && s_fallback.valid())
            obj = s_fallback;
        else
        {
            obj = new ResourceManager;
            if (registry) registry->addEntryToObjectCache("osgVerse.ResourceManager", obj.get(), DBL_MAX);
            else s_fallback = obj;
        }
    }
#endif
    s_manager = obj.get();
    return static_cast<ResourceManager*>(obj.get());
}

ResourceManager::ResourceManager()
    : _addedSincePrune(0)
{ }

ResourceManager::~ResourceManager()
{ }

void ResourceManager::noteInsertionLocked()
{
    // Paged scenes release resources continuously; prune tombstones from time to time so the
    // maps do not grow forever even when the same names are never looked up again.
    if (++_addedSincePrune < 4096) return;
    _addedSincePrune = 0;
    pruneExpiredLocked();
}

void ResourceManager::removeHashNamesLocked(Type type, unsigned long long hash)
{
    TypeAndHash hkey(type, hash);
    std::map<TypeAndHash, std::set<std::string>>::iterator hit = _hashNames.find(hkey);
    if (hit == _hashNames.end()) return;
    for (std::set<std::string>::const_iterator it = hit->second.begin();
         it != hit->second.end(); ++it)
    {
        TypeAndName key(type, *it);
        std::map<TypeAndName, HashSet>::iterator nit = _nameMap.find(key);
        if (nit != _nameMap.end())
        {
            nit->second.erase(hash);
            if (nit->second.empty()) _nameMap.erase(nit);
        }
    }
    _hashNames.erase(hit);
}

void ResourceManager::addNameLocked(Type type, const std::string& name, unsigned long long hash)
{
    if (name.empty()) return;
    TypeAndName key(type, name);
    _nameMap[key].insert(hash);
    _hashNames[TypeAndHash(type, hash)].insert(name);
}

void ResourceManager::eraseResourceLocked(Type type, unsigned long long hash)
{
    removeHashNamesLocked(type, hash);
    switch (type)
    {
    case IMAGE: _images.erase(hash); break;
    case BUFFER: _buffers.erase(hash); break;
    case SHADER: _shaders.erase(hash); break;
    case TEXTURE: _textures.erase(hash); break;
    default: break;
    }
}

void ResourceManager::pruneExpiredLocked()
{
    std::vector<std::pair<Type, unsigned long long>> expired;
    for (ImageMap::const_iterator it = _images.begin(); it != _images.end(); ++it)
        if (!it->second.valid()) expired.push_back(std::make_pair(IMAGE, it->first));
    for (BufferMap::const_iterator it = _buffers.begin(); it != _buffers.end(); ++it)
        if (!it->second.valid()) expired.push_back(std::make_pair(BUFFER, it->first));
    for (ShaderMap::const_iterator it = _shaders.begin(); it != _shaders.end(); ++it)
        if (!it->second.valid()) expired.push_back(std::make_pair(SHADER, it->first));
    for (TextureMap::const_iterator it = _textures.begin(); it != _textures.end(); ++it)
        if (!it->second.valid()) expired.push_back(std::make_pair(TEXTURE, it->first));
    for (size_t i = 0; i < expired.size(); ++i)
        eraseResourceLocked(expired[i].first, expired[i].second);
}

void ResourceManager::pruneExpired()
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    pruneExpiredLocked();
}

std::vector<osg::Image*> ResourceManager::getImages(const std::string& name) const
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    std::vector<osg::Image*> result;
    TypeAndName t(IMAGE, name);
    std::map<TypeAndName, HashSet>::const_iterator it = _nameMap.find(t);
    if (it != _nameMap.end())
    {
        std::vector<unsigned long long> expired;
        HashSet hashes = it->second;
        for (HashSet::const_iterator it2 = hashes.begin(); it2 != hashes.end(); ++it2)
        {
            ImageMap::const_iterator itR = _images.find(*it2);
            if (itR == _images.end()) continue;
            osg::Image* image = itR->second.get();
            if (image) result.push_back(image); else expired.push_back(*it2);
        }
        if (!expired.empty())
        {
            ResourceManager* self = const_cast<ResourceManager*>(this);
            for (size_t i = 0; i < expired.size(); ++i) self->eraseResourceLocked(IMAGE, expired[i]);
        }
    }
    return result;
}

std::vector<osg::BufferData*> ResourceManager::getBuffers(const std::string& name) const
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    std::vector<osg::BufferData*> result;
    TypeAndName t(BUFFER, name);
    std::map<TypeAndName, HashSet>::const_iterator it = _nameMap.find(t);
    if (it != _nameMap.end())
    {
        std::vector<unsigned long long> expired;
        HashSet hashes = it->second;
        for (HashSet::const_iterator it2 = hashes.begin(); it2 != hashes.end(); ++it2)
        {
            BufferMap::const_iterator itR = _buffers.find(*it2);
            if (itR == _buffers.end()) continue;
            osg::BufferData* buffer = itR->second.get();
            if (buffer) result.push_back(buffer); else expired.push_back(*it2);
        }
        if (!expired.empty())
        {
            ResourceManager* self = const_cast<ResourceManager*>(this);
            for (size_t i = 0; i < expired.size(); ++i) self->eraseResourceLocked(BUFFER, expired[i]);
        }
    }
    return result;
}

std::vector<osg::Shader*> ResourceManager::getShaders(const std::string& name) const
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    std::vector<osg::Shader*> result;
    TypeAndName t(SHADER, name);
    std::map<TypeAndName, HashSet>::const_iterator it = _nameMap.find(t);
    if (it != _nameMap.end())
    {
        std::vector<unsigned long long> expired;
        HashSet hashes = it->second;
        for (HashSet::const_iterator it2 = hashes.begin(); it2 != hashes.end(); ++it2)
        {
            ShaderMap::const_iterator itR = _shaders.find(*it2);
            if (itR == _shaders.end()) continue;
            osg::Shader* shader = itR->second.get();
            if (shader) result.push_back(shader); else expired.push_back(*it2);
        }
        if (!expired.empty())
        {
            ResourceManager* self = const_cast<ResourceManager*>(this);
            for (size_t i = 0; i < expired.size(); ++i) self->eraseResourceLocked(SHADER, expired[i]);
        }
    }
    return result;
}

std::vector<osg::Texture*> ResourceManager::getTextures(const std::string& name) const
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    std::vector<osg::Texture*> result;
    TypeAndName t(TEXTURE, name);
    std::map<TypeAndName, HashSet>::const_iterator it = _nameMap.find(t);
    if (it != _nameMap.end())
    {
        std::vector<unsigned long long> expired;
        HashSet hashes = it->second;
        for (HashSet::const_iterator it2 = hashes.begin(); it2 != hashes.end(); ++it2)
        {
            TextureMap::const_iterator itR = _textures.find(*it2);
            if (itR == _textures.end()) continue;
            osg::Texture* texture = itR->second.get();
            if (texture) result.push_back(texture); else expired.push_back(*it2);
        }
        if (!expired.empty())
        {
            ResourceManager* self = const_cast<ResourceManager*>(this);
            for (size_t i = 0; i < expired.size(); ++i) self->eraseResourceLocked(TEXTURE, expired[i]);
        }
    }
    return result;
}

osg::Image* ResourceManager::shareImage(osg::Image* image, bool addIfNotShared)
{
    if (!image || !image->data() || image->getTotalDataSize() == 0) return NULL;
    std::lock_guard<std::recursive_mutex> lock(_mutex);

    // Fast path: same source file name and layout -> reuse without hashing all pixels
    std::string name = image->getFileName();
    if (!name.empty())
    {
        TypeAndName key(IMAGE, name);
        std::map<TypeAndName, HashSet>::iterator nit = _nameMap.find(key);
        if (nit != _nameMap.end())
        {
            std::vector<unsigned long long> expired;
            osg::Image* found = NULL; unsigned long long foundHash = 0;
            HashSet hashes = nit->second;
            for (HashSet::const_iterator it = hashes.begin(); it != hashes.end(); ++it)
            {
                ImageMap::iterator itR = _images.find(*it);
                if (itR == _images.end()) continue;
                osg::Image* existing = itR->second.get();
                if (!existing) { expired.push_back(*it); continue; }
                if (isSameImageLayout(*existing, *image))
                { found = existing; foundHash = *it; break; }
            }
            for (size_t i = 0; i < expired.size(); ++i) eraseResourceLocked(IMAGE, expired[i]);
            if (found) return found;
        }
    }

    unsigned long long hash = Hash::getImage(*image);
    ImageMap::iterator it = _images.find(hash);
    if (it != _images.end())
    {
        osg::Image* existing = it->second.get();
        if (existing)
        {
            addNameLocked(IMAGE, name, hash); return existing;
        }
        eraseResourceLocked(IMAGE, hash);
    }
    if (!addIfNotShared) return NULL;
    _images[hash] = image;
    addNameLocked(IMAGE, name, hash);
    noteInsertionLocked();
    return image;
}

osg::BufferData* ResourceManager::shareBuffer(osg::BufferData* buffer, bool addIfNotShared)
{
    if (!buffer || !buffer->getDataPointer() || buffer->getTotalDataSize() == 0) return NULL;
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    unsigned long long hash = Hash::getBuffer(*buffer);
    BufferMap::iterator it = _buffers.find(hash);
    if (it != _buffers.end())
    {
        osg::BufferData* existing = it->second.get();
        if (existing) return existing;
        eraseResourceLocked(BUFFER, hash);
    }
    if (!addIfNotShared) return NULL;
    _buffers[hash] = buffer;
    addNameLocked(BUFFER, buffer->getName(), hash);
    noteInsertionLocked();
    return buffer;
}

osg::Shader* ResourceManager::shareShader(osg::Shader* shader, bool addIfNotShared)
{
    if (!shader) return NULL;
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    unsigned long long hash = Hash::getShader(*shader);
    ShaderMap::iterator it = _shaders.find(hash);
    if (it != _shaders.end())
    {
        osg::Shader* existing = it->second.get();
        if (existing) return existing;
        eraseResourceLocked(SHADER, hash);
    }
    if (!addIfNotShared) return NULL;
    _shaders[hash] = shader;
    addNameLocked(SHADER, shader->getName(), hash);
    noteInsertionLocked();
    return shader;
}

osg::Texture* ResourceManager::shareTexture(osg::Texture* texture, bool addIfNotShared)
{
    if (!texture) return NULL;
    std::lock_guard<std::recursive_mutex> lock(_mutex);

    // Fast path: same source image file name and texture layout -> reuse without hashing images
    std::string name = getTextureName(texture);
    if (!name.empty())
    {
        TypeAndName key(TEXTURE, name);
        std::map<TypeAndName, HashSet>::iterator nit = _nameMap.find(key);
        if (nit != _nameMap.end())
        {
            std::vector<unsigned long long> expired;
            osg::Texture* found = NULL;
            unsigned long long layoutHash = Hash::getTexture(*texture, false);
            HashSet hashes = nit->second;
            for (HashSet::const_iterator it = hashes.begin(); it != hashes.end(); ++it)
            {
                TextureMap::iterator itR = _textures.find(*it);
                if (itR == _textures.end()) continue;
                osg::Texture* existing = itR->second.get();
                if (!existing) { expired.push_back(*it); continue; }
                if (Hash::getTexture(*existing, false) == layoutHash) { found = existing; break; }
            }
            for (size_t i = 0; i < expired.size(); ++i) eraseResourceLocked(TEXTURE, expired[i]);
            if (found) return found;
        }
    }

    unsigned long long hash = Hash::getTexture(*texture, true);
    TextureMap::iterator it = _textures.find(hash);
    if (it != _textures.end())
    {
        osg::Texture* existing = it->second.get();
        if (existing)
        {
            addNameLocked(TEXTURE, name, hash); return existing;
        }
        eraseResourceLocked(TEXTURE, hash);
    }
    if (!addIfNotShared) return NULL;
    _textures[hash] = texture;
    addNameLocked(TEXTURE, name, hash);
    noteInsertionLocked();
    return texture;
}

void ResourceManager::shareStateSet(osg::StateSet& ss, unsigned int options)
{
    struct TextureChange
    {
        unsigned int unit;
        osg::ref_ptr<osg::Texture> texture;
        osg::StateAttribute::OverrideValue value;
    };
    std::vector<TextureChange> textureChanges;

    if (options & (SHARE_IMAGES | SHARE_TEXTURES))
    {
        const osg::StateSet::TextureAttributeList& texAttrs = ss.getTextureAttributeList();
        for (unsigned int unit = 0; unit < (unsigned int)texAttrs.size(); ++unit)
        {
            const osg::StateSet::AttributeList& attrs = texAttrs[unit];
            for (osg::StateSet::AttributeList::const_iterator it = attrs.begin();
                 it != attrs.end(); ++it)
            {
                if (it->second.first->getType() != osg::StateAttribute::TEXTURE) continue;
                osg::Texture* tex = dynamic_cast<osg::Texture*>(it->second.first.get());
                if (!tex) continue;
                if (options & SHARE_IMAGES)
                {
                    for (unsigned int i = 0; i < tex->getNumImages(); ++i)
                    {
                        osg::Image* img = tex->getImage(i);
                        if (!img) continue;
                        osg::Image* shared = shareImage(img, true);
                        if (shared && shared != img) tex->setImage(i, shared);
                    }
                }
                if (options & SHARE_TEXTURES)
                {
                    osg::Texture* shared = shareTexture(tex, true);
                    if (shared && shared != tex)
                    {
                        TextureChange change;
                        change.unit = unit; change.texture = shared; change.value = it->second.second;
                        textureChanges.push_back(change);
                    }
                }
            }
        }
        for (size_t i = 0; i < textureChanges.size(); ++i)
        {
            const TextureChange& c = textureChanges[i];
            // Stored attribute values only keep OVERRIDE/PROTECTED bits; restore ON so
            // the associated texture GL mode stays enabled as before
            ss.setTextureAttributeAndModes(c.unit, c.texture.get(),
                (osg::StateAttribute::GLModeValue)(osg::StateAttribute::ON | c.value));
        }
    }

    if (options & SHARE_SHADERS)
    {
        const osg::StateSet::AttributeList& attrs = ss.getAttributeList();
        for (osg::StateSet::AttributeList::const_iterator it = attrs.begin();
             it != attrs.end(); ++it)
        {
            if (it->second.first->getType() != osg::StateAttribute::PROGRAM) continue;
            osg::Program* program = dynamic_cast<osg::Program*>(it->second.first.get());
            if (!program || program->getNumShaders() == 0) continue;

            std::vector<osg::ref_ptr<osg::Shader>> oldShaders, sharedShaders;
            bool changed = false;
            for (unsigned int i = 0; i < program->getNumShaders(); ++i)
            {
                osg::Shader* shader = program->getShader(i);
                oldShaders.push_back(shader);
                osg::Shader* shared = shader ? shareShader(shader, true) : NULL;
                sharedShaders.push_back(shared ? shared : shader);
                if (shared && shared != shader) changed = true;
            }
            if (changed)
            {
                for (size_t i = 0; i < oldShaders.size(); ++i)
                    if (oldShaders[i].valid()) program->removeShader(oldShaders[i].get());
                for (size_t i = 0; i < sharedShaders.size(); ++i)
                    if (sharedShaders[i].valid()) program->addShader(sharedShaders[i].get());
            }
        }
    }
}

void ResourceManager::shareNodeResources(osg::Node& node, unsigned int options)
{
    if (options == SHARE_NONE) return;
    ResourceSharingVisitor visitor(this, options);
    node.accept(visitor);
}

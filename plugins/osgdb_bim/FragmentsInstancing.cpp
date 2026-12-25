#include "FragmentsInstancing.h"
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/GLExtensions>
#include <osg/LOD>
#include <osg/Material>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osg/RenderInfo>
#include <osg/State>
#include <osg/StateSet>
#include <osg/Version>
#include <bim/BimScene.h>
#include <osgDB/Options>
#include <readerwriter/Utilities.h>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace bim_plugin
{

namespace
{

// GLCore stores glVertexAttribDivisor() in the currently bound VAO. OSG applies
// VertexAttribDivisor as a StateAttribute *before* Drawable::draw() binds the
// geometry's VAO, so on core profiles it hits VAO 0 and leaves the divisor at 0
// in the real VAO. A draw callback runs after the VAO is bound, so set the
// divisors there and reset them afterwards to avoid polluting the state stack.
// Same pattern as LoadSceneGLTF::InstanceDivisorCallback.
class FragmentsInstanceDivisorCallback : public osg::Drawable::DrawCallback
{
public:
    FragmentsInstanceDivisorCallback() {}
    FragmentsInstanceDivisorCallback(const FragmentsInstanceDivisorCallback& rhs,
                                     const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
        : osg::Drawable::DrawCallback(rhs, op), _slots(rhs._slots) {}

    virtual osg::Object* cloneType() const { return new FragmentsInstanceDivisorCallback(); }
    virtual osg::Object* clone(const osg::CopyOp& op) const
    { return new FragmentsInstanceDivisorCallback(*this, op); }
    virtual bool isSameKindAs(const osg::Object* obj) const
    { return dynamic_cast<const FragmentsInstanceDivisorCallback*>(obj) != NULL; }
    virtual const char* libraryName() const { return "osgVerse"; }
    virtual const char* className() const { return "FragmentsInstanceDivisorCallback"; }

    void addSlot(unsigned int slot) { _slots.push_back(slot); }

    virtual void drawImplementation(osg::RenderInfo& renderInfo,
                                    const osg::Drawable* drawable) const
    {
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
        osg::State* state = renderInfo.getState();
        const osg::GLExtensions* ext = state ? state->get<osg::GLExtensions>() : NULL;
        if (ext && ext->glVertexAttribDivisor)
            for (size_t i = 0; i < _slots.size(); ++i)
                ext->glVertexAttribDivisor(_slots[i], 1);
        drawable->drawImplementation(renderInfo);
        if (ext && ext->glVertexAttribDivisor)
            for (size_t i = 0; i < _slots.size(); ++i)
                ext->glVertexAttribDivisor(_slots[i], 0);
#else
        typedef void (GL_APIENTRY *PFNGLVERTEXATTRIBDIVISORPROC)(GLuint index, GLuint divisor);
        PFNGLVERTEXATTRIBDIVISORPROC divisorFunc = NULL;
        osg::setGLExtensionFuncPtr(divisorFunc, "glVertexAttribDivisor", "glVertexAttribDivisorARB");
        if (divisorFunc)
            for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 1);
        drawable->drawImplementation(renderInfo);
        if (divisorFunc)
            for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 0);
#endif
    }

protected:
    std::vector<unsigned int> _slots;
};

struct MaterialSignature
{
    unsigned int r, g, b, a;  // float bit patterns, so the key is order-stable
    bool doubleSided;
    bool transparent;

    MaterialSignature() : r(0), g(0), b(0), a(0), doubleSided(false), transparent(false) {}
    bool operator<(const MaterialSignature& o) const
    {
        if (r != o.r) return r < o.r;
        if (g != o.g) return g < o.g;
        if (b != o.b) return b < o.b;
        if (a != o.a) return a < o.a;
        if (doubleSided != o.doubleSided) return doubleSided < o.doubleSided;
        return transparent < o.transparent;
    }
};

struct BatchKey
{
    const osg::Geometry* geometry;
    const osg::Group* holder;
    MaterialSignature material;

    BatchKey() : geometry(NULL), holder(NULL) {}
    bool operator<(const BatchKey& o) const
    {
        if (geometry != o.geometry) return geometry < o.geometry;
        if (holder != o.holder) return holder < o.holder;
        return material < o.material;
    }
};

struct BatchItem
{
    BatchItem() : geometry(NULL), holder(NULL), materialState(NULL) {}
    osg::Geometry* geometry;
    osg::Group* holder;
    osg::StateSet* materialState;
    MaterialSignature material;
    std::vector<osg::Matrixd> matrices;
    std::vector<osg::Matrixd> worldMatrices;
    std::vector<osg::ref_ptr<osg::MatrixTransform>> parts;
};

static unsigned int floatBits(float value)
{
    unsigned int bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static float bitsToFloat(unsigned int bits)
{
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

static MaterialSignature materialSignature(const osg::StateSet* ss)
{
    MaterialSignature sig;
    if (!ss) return sig;

    const osg::Material* material = dynamic_cast<const osg::Material*>(
        ss->getAttribute(osg::StateAttribute::MATERIAL));
    if (material)
    {
        const osg::Vec4 color = material->getDiffuse(osg::Material::FRONT);
        sig.r = floatBits(color.r()); sig.g = floatBits(color.g());
        sig.b = floatBits(color.b()); sig.a = floatBits(color.a());
    }
    sig.doubleSided = (ss->getMode(GL_CULL_FACE) & osg::StateAttribute::ON) == 0;
    sig.transparent = (ss->getMode(GL_BLEND) & osg::StateAttribute::ON) != 0;
    return sig;
}

static bool isElementNode(const osg::Node* node)
{
    return node && bim::findElementInfo(node) != NULL;
}

// A part is a MatrixTransform holding exactly one Geode with one osg::Geometry.
// Returns NULL for anything else so unusual graphs keep their original path.
static osg::Geometry* partGeometry(const osg::MatrixTransform* part)
{
    if (!part) return NULL;
    osg::Geometry* result = NULL;
    int count = 0;
    for (unsigned int i = 0; i < part->getNumChildren(); ++i)
    {
        const osg::Geode* geode = part->getChild(i) ? part->getChild(i)->asGeode() : NULL;
        if (!geode) continue;
        for (unsigned int j = 0; j < geode->getNumDrawables(); ++j)
        {
            const osg::Geometry* geometry = dynamic_cast<const osg::Geometry*>(geode->getDrawable(j));
            if (!geometry) continue;
            ++count;
            if (!result) result = const_cast<osg::Geometry*>(geometry);
        }
    }
    return count == 1 ? result : NULL;
}

class BatchCollector
{
public:
    explicit BatchCollector(FragmentsInstancingStats& stats)
        : _stats(stats) {}

    void collect(osg::Group* root)
    {
        if (!root) return;
        walkNode(root, osg::Matrixd::identity(), root, osg::Matrixd::identity());
    }

    std::map<BatchKey, BatchItem>& batches() { return _batches; }
    const std::map<BatchKey, BatchItem>& batches() const { return _batches; }

protected:
    void walkNode(osg::Node* node, const osg::Matrixd& parentWorld,
                  osg::Group* holderForElement, const osg::Matrixd& holderWorld)
    {
        if (!node) return;
        if (isElementNode(node))
        {
            collectElement(node, parentWorld, holderForElement, holderWorld);
            return;
        }

        osg::Matrixd world = parentWorld;
        const osg::MatrixTransform* mt = dynamic_cast<const osg::MatrixTransform*>(node);
        if (mt) world = mt->getMatrix() * parentWorld;

        osg::Group* group = node->asGroup();
        if (!group) return;

        // Batches attach to the nearest cell group (fragment_cell /
        // fragment_cell_detail) so LOD cells keep their distance scheduling. Outside
        // of cells all batches live under the root: BIM spatial groups can contain
        // only a single element each (e.g. per-element "Model" leaves), and using
        // them as the key would prevent any batching altogether. An osg::LOD itself
        // is never a holder because its children need ranges; the detail group
        // created by Scene::groupCells() is.
        const std::string& name = group->getName();
        const bool isCell = (name == "fragment_cell" || name == "fragment_cell_detail");
        osg::Group* nextHolder = isCell ? group : holderForElement;
        const osg::Matrixd nextHolderWorld = isCell ? world : holderWorld;
        for (unsigned int i = 0; i < group->getNumChildren(); ++i)
            walkNode(group->getChild(i), world, nextHolder, nextHolderWorld);
    }

    void collectElement(osg::Node* elementNode, const osg::Matrixd& parentWorld,
                        osg::Group* holder, const osg::Matrixd& holderWorld)
    {
        if (!holder) return;
        osg::Matrixd inverseHolder = osg::Matrixd::identity();
        if (!holderWorld.isIdentity())
        {
            std::map<const osg::Group*, osg::Matrixd>::iterator it = _inverseHolder.find(holder);
            if (it == _inverseHolder.end())
                it = _inverseHolder.insert(std::make_pair(holder, osg::Matrixd::inverse(holderWorld))).first;
            inverseHolder = it->second;
        }

        osg::Group* elementGroup = elementNode->asGroup();
        if (!elementGroup) return;
        for (unsigned int i = 0; i < elementGroup->getNumChildren(); ++i)
        {
            osg::MatrixTransform* part = dynamic_cast<osg::MatrixTransform*>(elementGroup->getChild(i));
            if (!part) continue;
            osg::Geometry* geometry = partGeometry(part);
            if (!geometry) continue;

            ++_stats.parts;
            osg::StateSet* materialState = part->getStateSet();
            const MaterialSignature sig = materialSignature(materialState);
            BatchKey key;
            key.geometry = geometry; key.holder = holder; key.material = sig;

            std::map<BatchKey, BatchItem>::iterator it = _batches.find(key);
            if (it == _batches.end())
            {
                BatchItem item;
                item.geometry = geometry; item.holder = holder;
                item.materialState = materialState; item.material = sig;
                it = _batches.insert(std::make_pair(key, item)).first;
            }

            const osg::Matrixd partWorld = part->getMatrix() * parentWorld;
            it->second.matrices.push_back(partWorld * inverseHolder);
            it->second.worldMatrices.push_back(partWorld);
            it->second.parts.push_back(part);
        }
    }

    FragmentsInstancingStats& _stats;
    std::map<BatchKey, BatchItem> _batches;
    std::map<const osg::Group*, osg::Matrixd> _inverseHolder;
};

static osg::Geometry* buildBatchGeometry(const BatchItem& item,
                                         const FragmentsInstanceDivisorCallback* divisorCB)
{
    if (!item.geometry || item.matrices.size() < 2) return NULL;

    osg::ref_ptr<osg::Geometry> batch = dynamic_cast<osg::Geometry*>(
        item.geometry->clone(osg::CopyOp::SHALLOW_COPY));
    if (!batch.valid()) return NULL;

    // The prototype primitives are shared with the semantic tree: replace them
    // with shallow clones carrying the instance count for this batch.
    const unsigned int primitiveCount = item.geometry->getNumPrimitiveSets();
    while (batch->getNumPrimitiveSets() > 0) batch->removePrimitiveSet(0);
    for (unsigned int p = 0; p < primitiveCount; ++p)
    {
        const osg::PrimitiveSet* source = item.geometry->getPrimitiveSet(p);
        if (!source) continue;
        osg::PrimitiveSet* primitive = dynamic_cast<osg::PrimitiveSet*>(
            source->clone(osg::CopyOp::SHALLOW_COPY));
        if (!primitive) continue;
        primitive->setNumInstances(static_cast<int>(item.matrices.size()));
        primitive->dirty();
        batch->addPrimitiveSet(primitive);
    }
    if (batch->getNumPrimitiveSets() == 0) return NULL;

    osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
    const int slotT = inst ? inst->getSlot(0) : -1;
    const int slotR = inst ? inst->getSlot(1) : -1;
    const int slotS = inst ? inst->getSlot(2) : -1;
    if (slotT < 0 || slotR < 0 || slotS < 0) return NULL;

    const size_t count = item.matrices.size();
    osg::ref_ptr<osg::Vec3Array> translations = new osg::Vec3Array(count);
    osg::ref_ptr<osg::Vec4Array> rotations = new osg::Vec4Array(count);
    osg::ref_ptr<osg::Vec3Array> scales = new osg::Vec3Array(count);
    osg::BoundingBox fullBB;
    osg::BoundingBox protoBB;
    const osg::Vec3Array* vertices = dynamic_cast<const osg::Vec3Array*>(
        item.geometry->getVertexArray());
    if (vertices)
        for (size_t i = 0; i < vertices->size(); ++i) protoBB.expandBy((*vertices)[i]);

    for (size_t i = 0; i < count; ++i)
    {
        osg::Vec3f t, s;
        osg::Quat q, so;
        item.matrices[i].decompose(t, q, s, so);
        const double qLen = std::sqrt(q.x() * q.x() + q.y() * q.y() +
                                      q.z() * q.z() + q.w() * q.w());
        if (qLen > 1e-12)
        {
            const double inv = 1.0 / qLen;
            q = osg::Quat(q.x() * inv, q.y() * inv, q.z() * inv, q.w() * inv);
        }
        else q = osg::Quat();
        (*translations)[i] = t;
        (*rotations)[i] = osg::Vec4(q.x(), q.y(), q.z(), q.w());
        (*scales)[i] = s;

        if (protoBB.valid())
        {
            for (int c = 0; c < 8; ++c)
            {
                const osg::Vec3d p = osg::Vec3d(protoBB.corner(c)) * item.matrices[i];
                fullBB.expandBy(osg::Vec3(static_cast<float>(p.x()), static_cast<float>(p.y()),
                                          static_cast<float>(p.z())));
            }
        }
    }

    batch->setName("fragment_instanced_batch");
    batch->setVertexAttribArray(slotT, translations.get(), osg::Array::BIND_PER_VERTEX);
    batch->setVertexAttribArray(slotR, rotations.get(), osg::Array::BIND_PER_VERTEX);
    batch->setVertexAttribArray(slotS, scales.get(), osg::Array::BIND_PER_VERTEX);
    batch->setDrawCallback(const_cast<FragmentsInstanceDivisorCallback*>(divisorCB));
    if (fullBB.valid()) batch->setInitialBound(fullBB);
    batch->dirtyBound();
    batch->setDataVariance(osg::Object::STATIC);

    osg::ref_ptr<osg::StateSet> geometryState;
    if (item.geometry->getStateSet())
        geometryState = new osg::StateSet(*item.geometry->getStateSet(), osg::CopyOp::SHALLOW_COPY);
    else
        geometryState = new osg::StateSet;
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
    geometryState->setDefine("VERSE_INSTANCING");
#endif
    batch->setStateSet(geometryState.get());
    return batch.release();
}

} // namespace

FragmentsInstancingStats buildFragmentsInstancingLayer(osg::Group* root, bool verbose)
{
    FragmentsInstancingStats stats;
    if (!root) return stats;

    osgVerse::InstancingData* inst = osgVerse::InstancingData::get();
    const int slotT = inst ? inst->getSlot(0) : -1;
    const int slotR = inst ? inst->getSlot(1) : -1;
    const int slotS = inst ? inst->getSlot(2) : -1;
    if (slotT < 0 || slotR < 0 || slotS < 0)
    {
        OSG_WARN << "[ReaderWriterBIM] FragmentsInstancing requested but pipeline instancing is "
                 << "disabled (call InstancingData::instance() and set "
                 << "Instancing_Pipeline before loading, plus enableInstancing in "
                 << "StandardPipelineParameters); keeping the standard scene" << std::endl;
        return stats;
    }

    BatchCollector collector(stats);
    collector.collect(root);
    stats.drawCallsBefore = stats.parts;

    osg::ref_ptr<FragmentsInstanceDivisorCallback> divisorCB = new FragmentsInstanceDivisorCallback;
    divisorCB->addSlot((unsigned int)slotT);
    divisorCB->addSlot((unsigned int)slotR);
    divisorCB->addSlot((unsigned int)slotS);

    std::map<BatchKey, BatchItem>& batches = collector.batches();
    for (std::map<BatchKey, BatchItem>::iterator it = batches.begin(); it != batches.end(); ++it)
    {
        BatchItem& item = it->second;
        if (item.matrices.size() < 2) continue;

        osg::ref_ptr<osg::Geometry> batchGeom = buildBatchGeometry(item, divisorCB.get());
        if (!batchGeom.valid()) continue;

        osg::ref_ptr<osg::Geode> batchGeode = new osg::Geode;
        batchGeode->setName("fragment_instanced_batch");
        batchGeode->addDrawable(batchGeom.get());
        if (item.materialState)
        {
            osg::ref_ptr<osg::StateSet> materialState = new osg::StateSet(
                *item.materialState, osg::CopyOp::SHALLOW_COPY);
            batchGeode->setStateSet(materialState.get());
        }
        item.holder->addChild(batchGeode.get());

        for (size_t i = 0; i < item.parts.size(); ++i)
        {
            if (item.parts[i].valid())
            {
                item.parts[i]->setNodeMask(0);
                ++stats.hiddenParts;
            }
        }
        stats.instances += item.matrices.size();
        ++stats.batches;
    }

    stats.drawCallsAfter = stats.batches + (stats.parts > stats.hiddenParts
                                            ? stats.parts - stats.hiddenParts : 0);
    stats.valid = true;
    if (verbose && stats.batches > 0)
    {
        OSG_INFO << "[ReaderWriterBIM] Fragments instancing: " << stats.parts << " parts -> "
                 << stats.batches << " batches / " << stats.instances << " instances (draw calls "
                 << stats.drawCallsBefore << " -> " << stats.drawCallsAfter << ")" << std::endl;
    }
    return stats;
}

void collectFragmentsBatches(osg::Group* root, std::vector<FragmentsBatchItem>& out, size_t* partCount)
{
    out.clear();
    if (partCount) *partCount = 0;
    if (!root) return;

    FragmentsInstancingStats stats;
    BatchCollector collector(stats);
    collector.collect(root);
    if (partCount) *partCount = stats.parts;

    std::map<BatchKey, BatchItem>& batches = collector.batches();
    out.reserve(batches.size());
    for (std::map<BatchKey, BatchItem>::iterator it = batches.begin(); it != batches.end(); ++it)
    {
        BatchItem& source = it->second;
        const MaterialSignature& sig = source.material;
        FragmentsBatchItem item;
        item.geometry = source.geometry;
        item.holder = source.holder;
        item.materialState = source.materialState;
        item.color[0] = bitsToFloat(sig.r); item.color[1] = bitsToFloat(sig.g);
        item.color[2] = bitsToFloat(sig.b); item.color[3] = bitsToFloat(sig.a);
        item.doubleSided = sig.doubleSided;
        item.transparent = sig.transparent;
        item.matrices.swap(source.matrices);
        item.worldMatrices.swap(source.worldMatrices);
        item.parts.swap(source.parts);
        out.push_back(std::move(item));
    }
}

} // namespace bim_plugin

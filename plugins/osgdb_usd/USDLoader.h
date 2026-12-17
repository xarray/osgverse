#ifndef OSGVERSE_USDLOADER_H
#define OSGVERSE_USDLOADER_H

#include <osg/Node>
#include <osg/Image>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec4>
#include <osgDB/Options>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <nanousd/nanousdapi.h>

namespace osgVerse
{
    class USDLoader;

    /** Result of one schema/object builder. */
    struct USDObjectBuildResult
    {
        osg::ref_ptr<osg::Node> node;
        bool skipChildren;
        USDObjectBuildResult() : skipChildren(false) {}
        USDObjectBuildResult(osg::Node* n, bool skip = false)
        : node(n), skipChildren(skip) {}
    };

    /** Builder callback for one USD schema or type name. */
    typedef std::function<USDObjectBuildResult(USDLoader&, NanousdPrim, const std::string&)>
        USDObjectBuilder;

    /** Registry of USD object builders.
        Built-in builders cover the common geometry/material/light schemas; external code can
        register more schema names or load extra schema definitions from JSON (the nanousd
        schema registry mechanism) without changing the traversal core. */
    class USDSchemaRegistry
    {
    public:
        static USDSchemaRegistry& instance();

        void registerBuilder(const std::string& schemaName, const USDObjectBuilder& builder,
                             int priority = 0);
        bool registerSchemaJSON(const std::string& json);
        bool findBuilder(NanousdPrim prim, const std::string& typeName,
                         USDObjectBuilder& builder) const;
        bool hasBuilder(const std::string& schemaName) const;

    protected:
        struct BuilderEntry
        {
            std::string name;
            int priority;
            int order;
            USDObjectBuilder builder;
        };
        std::vector<BuilderEntry> _entries;
        int _nextOrder;

        USDSchemaRegistry();
        void registerBuiltins();
    };

    /** USD scene loader backed by nanousd (USDA / USDC / USDZ, with composition).
        The loader instance is passed to object builders so they can access stage/asset helpers
        and share material states. */
    class USDLoader : public osg::Referenced
    {
    public:
        USDLoader(const std::string& file, const osgDB::Options* options);

        osg::ref_ptr<osg::Node> load();

        /** Accessors for schema builders and extension modules */
        NanousdStage getStage() const { return _stage; }
        const std::string& getSceneDirectory() const { return _dir; }
        double getTime() const { return _time; }
        osg::StateSet* findMaterialForPrim(NanousdPrim prim);
        osg::StateSet* getMaterialStateSet(const std::string& materialPath);
        osg::Vec4 getDisplayColor(NanousdPrim prim) const;
        osg::ref_ptr<osg::Texture2D> loadTextureAsset(const std::string& assetPath,
                                                      const std::string& wrapS,
                                                      const std::string& wrapT);

    protected:
        virtual ~USDLoader();

        NanousdStage _stage;
        std::string _file, _dir;
        double _time;
        std::string _upAxisOption;
        bool _applyMetersPerUnit;
        std::map<std::string, osg::ref_ptr<osg::StateSet> > _materials;
        std::map<std::string, osg::ref_ptr<osg::Image> > _images;
    };

    /** Convenience entry: load a USD file through the registered builders */
    osg::ref_ptr<osg::Node> loadUSD(const std::string& file,
                                    const osgDB::Options* options = NULL);
}

#endif

#ifndef OSGVERSE_CTL1_SHADER_H
#define OSGVERSE_CTL1_SHADER_H

#include <osg/Program>
#include <osg/Referenced>
#include <readerwriter/Export.h>
#include <map>
#include <string>

namespace osg { class StateSet; class Node; }

namespace osgVerse
{
    /** Per-material GBuffer program variants for the valdrada CTL1 city tiles.

        The ground sections are drawn with a cloned GBuffer ScriptableProgram whose
        vertex and fragment segments add a world-space position varying and the
        GM28-style road history details (wheel paths, rubber skids, oil blotches and
        sealed crack net). The clones are created lazily from the program registered
        by setBaseGbufferProgram(), so pager-loaded tiles automatically get the right
        variant without any per-frame uniform delivery.

        When no base program has been registered (e.g. osgconv reading a tile with no
        viewer), every function here is a no-op and the ordinary GBuffer path runs.
    */
    class OSGVERSE_RW_EXPORT Ctl1ShaderManager : public osg::Referenced
    {
    public:
        enum DetailBits
        {
            DETAIL_NONE = 0,
            DETAIL_WHEEL = 1,
            DETAIL_RUBBER = 2,
            DETAIL_OIL = 4,
            DETAIL_CRACK = 8,
            DETAIL_ALL = DETAIL_WHEEL | DETAIL_RUBBER | DETAIL_OIL | DETAIL_CRACK,
            DETAIL_BUILDING = 16
        };

        static Ctl1ShaderManager* instance();

        /** Register the stage GBuffer program to clone. Call after the pipeline is set up. */
        void setBaseGbufferProgram(osg::Program* program);

        /** Get (or lazily create) a clone with the requested detail bits injected. */
        osg::Program* getOrCreateProgram(unsigned int detailMask);

        bool isReady() const { return _base.valid(); }

        /** Smoke test: paint every CTL1 ground fragment red to prove injection works. */
        void setSmokeTest(bool on) { _smokeTest = on; }
        bool isSmokeTest() const { return _smokeTest; }

        /** POM relief strength in UV units (0 disables the parallax loop). */
        void setPomScale(float s) { _pomScale = s; }
        float getPomScale() const { return _pomScale; }

        /** Facade detail geometry layer (cornice/sill/AC/fire escape). */
        void setBuildingDetail(bool on) { _buildingDetail = on; }
        bool isBuildingDetail() const { return _buildingDetail; }
        void setRoadsEnabled(bool on) { _roadsEnabled = on; }
        bool isRoadsEnabled() const { return _roadsEnabled; }

    protected:
        Ctl1ShaderManager() : _smokeTest(false), _pomScale(0.012f), _buildingDetail(true),
                              _roadsEnabled(true) {}
        virtual ~Ctl1ShaderManager() {}

        osg::ref_ptr<osg::Program> _base;
        std::map<unsigned int, osg::ref_ptr<osg::Program> > _programs;
        bool _smokeTest;
        float _pomScale;
        bool _buildingDetail;
        bool _roadsEnabled;
    };

    /** Attach the variant matching a CTL1 ground section name ("asphalt", ...). */
    OSGVERSE_RW_EXPORT void applyCtl1GroundShader(osg::StateSet* ss, const std::string& styleName);

    /** Attach the facade/roof material program to a building geometry. */
    OSGVERSE_RW_EXPORT void applyCtl1BuildingShader(osg::StateSet* ss);

    /** Attach variants to already-built geometry (for the --eager load path). */
    OSGVERSE_RW_EXPORT void retrofitCtl1GroundShaders(osg::Node* root);
}

#endif

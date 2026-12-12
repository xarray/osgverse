#ifndef OSGVERSE_CTL1_SHADER_H
#define OSGVERSE_CTL1_SHADER_H

#include <osg/Program>
#include <osg/Referenced>
#include <osg/ref_ptr>
#include <readerwriter/Export.h>
#include <map>
#include <string>

namespace osg { class StateSet; class Node; class Texture2D; }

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
            // Wheel paths, rubber skids, oil blotches and crack sealing are one
            // GLSL block; separate bits here were never selectable and only
            // multiplied program-cache variants.
            DETAIL_ALL = 1,
            DETAIL_BUILDING = 2,
            DETAIL_AO = 4,
            DETAIL_SIDEWALK = 8,
            DETAIL_GROUND_PATCH = 16,
            DETAIL_ASPHALT_RECIPE = 32,
            DETAIL_PUDDLE = 64,
            DETAIL_FAR_MASK = 128
        };

        static Ctl1ShaderManager* instance();

        /** Register the stage GBuffer program to clone. Call after the pipeline is set up. */
        void setBaseGbufferProgram(osg::Program* program);

        /** Get (or lazily create) a clone with the requested detail bits injected. */
        osg::Program* getOrCreateProgram(unsigned int detailMask);

        bool isReady() const { return _base.valid(); }

        /** 128x128 R8/LUMINANCE mask: one texel per 512 m world tile. A set texel
            means the near tile is resident and far-LoD fragments there must be
            discarded (the client's NM24 gate). Set before tiles are paged in. */
        void setNearMaskTexture(osg::Texture2D* texture) { _nearMask = texture; }
        osg::Texture2D* getNearMaskTexture() const { return _nearMask.get(); }

        /** Smoke test: paint every CTL1 ground fragment red to prove injection works. */
        void setSmokeTest(bool on) { _smokeTest = on; }
        bool isSmokeTest() const { return _smokeTest; }

        /** POM relief strength in UV units (0 disables the parallax loop). */
        void setPomScale(float s) { _pomScale = s; }
        float getPomScale() const { return _pomScale; }

        /** Facade detail geometry layer (cornice/sill/AC/fire escape). */
        void setBuildingDetail(bool on) { _buildingDetail = on; }
        bool isBuildingDetail() const { return _buildingDetail; }
        /** Legacy approximate centre-line dashes. Baked road semantics are the
            default; this layer is an explicit A/B opt-in. */
        void setRoadsEnabled(bool on) { _roadsEnabled = on; }
        bool isRoadsEnabled() const { return _roadsEnabled; }
        /** Tree pits baked into tile geometry. The dataset already contains zebra
            crossings; procedural copies are a debug-only A/B opt-in. */
        void setGroundPropsEnabled(bool on) { _groundPropsEnabled = on; }
        bool isGroundPropsEnabled() const { return _groundPropsEnabled; }
        void setSyntheticCrosswalksEnabled(bool on) { _syntheticCrosswalksEnabled = on; }
        bool isSyntheticCrosswalksEnabled() const { return _syntheticCrosswalksEnabled; }
        /** Baked contact AO packed into ground vertex colour alpha. */
        void setGroundAOEnabled(bool on) { _groundAOEnabled = on; }
        bool isGroundAOEnabled() const { return _groundAOEnabled; }
        /** Sidewalk/plaza slab joints, per-slab tone and wear scuffs. */
        void setSidewalkDetail(bool on) { _sidewalkDetail = on; }
        bool isSidewalkDetail() const { return _sidewalkDetail; }
        /** Low-frequency dry/lush patches on grass and soil trails. */
        void setGroundPatchesEnabled(bool on) { _groundPatchesEnabled = on; }
        bool isGroundPatchesEnabled() const { return _groundPatchesEnabled; }
        /** Subdivided grass/soil/plaza geometry with 2-8 cm world-space relief. */
        void setGroundReliefEnabled(bool on) { _groundReliefEnabled = on; }
        bool isGroundReliefEnabled() const { return _groundReliefEnabled; }
        /** Asphalt repair patches, wet oil stains and POM-height bump. */
        void setAsphaltRecipeEnabled(bool on) { _asphaltRecipeEnabled = on; }
        bool isAsphaltRecipeEnabled() const { return _asphaltRecipeEnabled; }
        /** Bump strength derived from the roughness-height field (0 disables). */
        void setBumpScale(float s) { _bumpScale = s; }
        float getBumpScale() const { return _bumpScale; }
        /** Keep the bump normal derived from the POM-shifted UV (A/B: --no-pom-normal). */
        void setPomNormalEnabled(bool on) { _pomNormalEnabled = on; }
        bool isPomNormalEnabled() const { return _pomNormalEnabled; }
        /** Low-area puddles: mask packed in texCoord1.y, daylight strength default. */
        void setPuddlesEnabled(bool on) { _puddlesEnabled = on; }
        bool isPuddlesEnabled() const { return _puddlesEnabled; }
        void setPuddleStrength(float s) { _puddleStrength = s; }
        float getPuddleStrength() const { return _puddleStrength; }
        /** When landmarks are drawn separately, skip positive-lmId tile massing. */
        void setLandmarksEnabled(bool on) { _landmarksEnabled = on; }
        bool isLandmarksEnabled() const { return _landmarksEnabled; }

        /** Pipeline::setInstancingEnabled() lives in a static library, so the CTL1 plugin
            would otherwise see its own copy of the flag. Publish the app's resolved
            attribute slots through this DLL-owned singleton before pager loading. */
        void setFurnitureInstancing(bool on, int slot0 = -1, int slot1 = -1, int slot2 = -1)
        {
            _furnInstancing = on;
            _furnSlots[0] = slot0; _furnSlots[1] = slot1; _furnSlots[2] = slot2;
        }
        bool getFurnitureInstancing(int slots[3]) const
        {
            slots[0] = _furnSlots[0]; slots[1] = _furnSlots[1]; slots[2] = _furnSlots[2];
            return _furnInstancing;
        }

    protected:
        Ctl1ShaderManager() : _smokeTest(false), _pomScale(0.012f), _buildingDetail(true),
                              _roadsEnabled(false), _groundPropsEnabled(true),
                              _syntheticCrosswalksEnabled(false), _groundAOEnabled(true),
                              _sidewalkDetail(true), _groundPatchesEnabled(true),
                              _groundReliefEnabled(true), _asphaltRecipeEnabled(true),
                              _bumpScale(16.0f), _pomNormalEnabled(true),
                              _puddlesEnabled(true), _puddleStrength(0.25f),
                              _landmarksEnabled(true), _furnInstancing(false),
                              _furnSlots{ -1, -1, -1 } {}
        virtual ~Ctl1ShaderManager() {}

        osg::ref_ptr<osg::Program> _base;
        osg::ref_ptr<osg::Texture2D> _nearMask;
        std::map<unsigned int, osg::ref_ptr<osg::Program> > _programs;
        bool _smokeTest;
        float _pomScale;
        bool _buildingDetail;
        bool _roadsEnabled;
        bool _groundPropsEnabled;
        bool _syntheticCrosswalksEnabled;
        bool _groundAOEnabled;
        bool _sidewalkDetail;
        bool _groundPatchesEnabled;
        bool _groundReliefEnabled;
        bool _asphaltRecipeEnabled;
        float _bumpScale;
        bool _pomNormalEnabled;
        bool _puddlesEnabled;
        float _puddleStrength;
        bool _landmarksEnabled;
        bool _furnInstancing;
        int _furnSlots[3];
    };

    /** Attach the variant matching a CTL1 ground section name ("asphalt", ...). */
    OSGVERSE_RW_EXPORT void applyCtl1GroundShader(osg::StateSet* ss, const std::string& styleName);

    /** Attach the facade/roof material program to a building geometry. */
    OSGVERSE_RW_EXPORT void applyCtl1BuildingShader(osg::StateSet* ss);

        /** Discard far-LoD fragments under resident near tiles (NM24 equivalent). */
        OSGVERSE_RW_EXPORT void applyCtl1FarMaskShader(osg::StateSet* ss);

    /** Attach variants to already-built geometry (for the --eager load path). */
    OSGVERSE_RW_EXPORT void retrofitCtl1GroundShaders(osg::Node* root);
}

#endif

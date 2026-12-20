#ifndef GAME_HUMANSCULPT_MHRMATERIALS_H
#define GAME_HUMANSCULPT_MHRMATERIALS_H

#include <osg/Program>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Vec3>
#include <string>
#include <vector>

namespace humansculpt
{
    enum MhrRenderMode
    {
        MHR_RENDER_CLAY = 0,
        MHR_RENDER_TEXTURED = 1,
        MHR_RENDER_WIREFRAME = 2
    };

    enum MhrMaterialKind
    {
        MHR_MATERIAL_SKIN = 0,
        MHR_MATERIAL_EYE = 1,
        MHR_MATERIAL_TEETH = 2
    };

    /** Compressed (WebP) skin / eye / teeth PBR material library and the
        lightweight osgVerse shader used for the skin preview. */
    class MhrMaterialLibrary
    {
    public:
        MhrMaterialLibrary();
        virtual ~MhrMaterialLibrary() {}

        /** Load textures from a directory containing skin_albedo.webp,
            skin_normal.webp, skin_orm.webp, eye_albedo.webp and teeth_albedo.webp. */
        bool load(const std::string& textureDir, std::string* error = NULL);
        bool isLoaded() const { return _loaded; }
        const std::string& getDirectory() const { return _directory; }
        double getLoadMs() const { return _loadMs; }
        double getTotalTextureMegabytes() const { return _totalBytes / (1024.0 * 1024.0); }
        int getTextureCount() const { return _textureCount; }

        /** Apply clay / textured / wireframe state to an existing mesh StateSet. */
        void applyRenderMode(osg::StateSet* stateSet, int mode);

        /** Create a complete state set for a material family (skin, eye, teeth). */
        osg::StateSet* createMaterialStateSet(int kind);

        /** Update the world-space camera uniform used by the skin shader. */
        void setCameraWorldPosition(const osg::Vec3& position);

        osg::Texture2D* getTexture(int kind, int slot) const;
        osg::Program* getProgram() const { return _skinProgram.get(); }

    protected:
        osg::Texture2D* loadTexture(const std::string& file, bool clampWrap);
        osg::Program* createProgram();
        void bindMaterial(osg::StateSet* stateSet, int kind);
        void bindDefaultTextures(osg::StateSet* stateSet);

        bool _loaded;
        std::string _directory;
        double _loadMs, _totalBytes;
        int _textureCount;
        osg::ref_ptr<osg::Texture2D> _skinAlbedo, _skinNormal, _skinOrm;
        osg::ref_ptr<osg::Texture2D> _eyeAlbedo, _teethAlbedo;
        osg::ref_ptr<osg::Texture2D> _defaultNormal, _defaultOrm;
        osg::ref_ptr<osg::Program> _skinProgram;
        osg::ref_ptr<osg::Uniform> _cameraUniform, _keyLightUniform;
    };
}

#endif

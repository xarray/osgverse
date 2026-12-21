#include "MhrMaterials.h"
#include <osg/PolygonMode>
#include <osg/Timer>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <cmath>
#include <ghc/filesystem.hpp>
#include <sstream>

namespace humansculpt
{
    namespace
    {
        const char* kSkinVertexShader =
            "uniform mat4 osg_ViewMatrixInverse;\n"
            "VERSE_VS_OUT vec3 vWorldPos;\n"
            "VERSE_VS_OUT vec3 vWorldNormal;\n"
            "VERSE_VS_OUT vec4 vUV;\n"
            "void main() {\n"
            "    vec4 wp = osg_ViewMatrixInverse * VERSE_MATRIX_MV * osg_Vertex;\n"
            "    vWorldPos = wp.xyz;\n"
            "    vWorldNormal = normalize(vec3(osg_ViewMatrixInverse * "
            "        vec4(VERSE_MATRIX_N * osg_Normal, 0.0)));\n"
            "    vUV = osg_MultiTexCoord0;\n"
            "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
            "}\n";

        const char* kSkinFragmentShader =
            "uniform sampler2D AlbedoMap, NormalMap, OrmMap;\n"
            "uniform vec3 CameraWorldPos, KeyLightDir;\n"
            "uniform float RoughnessScale, NormalScale, WrapAmount;\n"
            "VERSE_FS_IN vec3 vWorldPos;\n"
            "VERSE_FS_IN vec3 vWorldNormal;\n"
            "VERSE_FS_IN vec4 vUV;\n"
            "VERSE_FS_OUT vec4 fragData;\n"
            "void main() {\n"
            "    vec2 uv = vUV.xy;\n"
            "    vec3 albedo = VERSE_TEX2D(AlbedoMap, uv).rgb;\n"
            "    vec3 orm = VERSE_TEX2D(OrmMap, uv).rgb;\n"
            "    vec3 nm = VERSE_TEX2D(NormalMap, uv).xyz * 2.0 - 1.0;\n"
            "    vec3 N = normalize(vWorldNormal);\n"
            "    vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);\n"
            "    vec2 du1 = dFdx(uv), du2 = dFdy(uv);\n"
            "    vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);\n"
            "    vec3 T = dp2perp * du1.x + dp1perp * du2.x;\n"
            "    vec3 B = dp2perp * du1.y + dp1perp * du2.y;\n"
            "    float tb = max(dot(T, T), dot(B, B));\n"
            "    if (tb > 1e-14) {\n"
            "        float inv = inversesqrt(tb); T *= inv; B *= inv;\n"
            "        N = normalize(T * nm.x * NormalScale + B * nm.y * NormalScale + N * max(nm.z, 0.25));\n"
            "    }\n"
            "    vec3 V = normalize(CameraWorldPos - vWorldPos);\n"
            "    vec3 L = normalize(KeyLightDir);\n"
            "    float ndl = dot(N, L);\n"
            "    float wrap = clamp((ndl + WrapAmount) / (1.0 + WrapAmount), 0.0, 1.0);\n"
            "    float ndv = clamp(dot(N, V), 0.0, 1.0);\n"
            "    vec3 H = normalize(L + V);\n"
            "    float rough = clamp(orm.g * RoughnessScale, 0.08, 1.0);\n"
            "    float specPow = mix(96.0, 8.0, rough);\n"
            "    float spec = pow(max(dot(N, H), 0.0), specPow) * mix(0.32, 0.03, rough);\n"
            "    float ao = orm.r;\n"
            "    float metal = orm.b;\n"
            "    vec3 lightColor = vec3(1.0, 0.95, 0.90) * 0.98;\n"
            "    vec3 ambient = vec3(0.18, 0.19, 0.22);\n"
            "    vec3 color = albedo * (ambient * ao + lightColor * (0.16 + 0.78 * wrap) * (1.0 - 0.25 * metal));\n"
            "    float fill = clamp(dot(N, V) * 0.5 + 0.5, 0.0, 1.0);\n"
            "    color += albedo * vec3(0.12, 0.13, 0.15) * fill * ao;\n"
            "    color += lightColor * spec * max(ndl, 0.0) * ao;\n"
            "    fragData = vec4(clamp(color, 0.0, 1.0), 1.0);\n"
            "    VERSE_FS_FINAL(fragData);\n"
            "}\n";
    }

    MhrMaterialLibrary::MhrMaterialLibrary()
        : _loaded(false), _loadMs(0.0), _totalBytes(0.0), _textureCount(0)
    {}

    osg::Texture2D* MhrMaterialLibrary::loadTexture(const std::string& file, bool clampWrap)
    {
        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(file);
        if (!image.valid())
        {
            OSG_WARN << "[HumanSculpt] Failed to load texture: " << file << std::endl;
            return NULL;
        }
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(image.get());
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        tex->setWrap(osg::Texture::WRAP_S, clampWrap ? osg::Texture::CLAMP_TO_EDGE : osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, clampWrap ? osg::Texture::CLAMP_TO_EDGE : osg::Texture::REPEAT);
        tex->setResizeNonPowerOfTwoHint(false);
        try { ghc::filesystem::path p(file); _totalBytes += (double)ghc::filesystem::file_size(p); }
        catch (...) {}
        ++_textureCount;
        return tex.release();
    }

    osg::Program* MhrMaterialLibrary::createProgram()
    {
        osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX, kSkinVertexShader);
        osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT, kSkinFragmentShader);
        vs->setName("HumanSculpt_Skin_VS"); fs->setName("HumanSculpt_Skin_FS");
        int cxtVer = 0, glslVer = 0; osgVerse::guessOpenGLVersions(cxtVer, glslVer);
        osgVerse::Pipeline::createShaderDefinitions(vs.get(), cxtVer, glslVer);
        osgVerse::Pipeline::createShaderDefinitions(fs.get(), cxtVer, glslVer);
        osg::ref_ptr<osg::Program> prog = new osg::Program;
        prog->setName("HumanSculpt_SkinProgram");
        prog->addShader(vs.get()); prog->addShader(fs.get());
        return prog.release();
    }

    bool MhrMaterialLibrary::load(const std::string& textureDir, std::string* error)
    {
        _loaded = false;
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        std::string dir = textureDir;
        if (!dir.empty() && dir[dir.size() - 1] != '/' && dir[dir.size() - 1] != '\\') dir += '/';
        _directory = dir; _totalBytes = 0.0; _textureCount = 0;
        osg::ref_ptr<osg::Texture2D> albedo = loadTexture(dir + "skin_albedo.webp", false);
        osg::ref_ptr<osg::Texture2D> normal = loadTexture(dir + "skin_normal.webp", false);
        osg::ref_ptr<osg::Texture2D> orm = loadTexture(dir + "skin_orm.webp", false);
        osg::ref_ptr<osg::Texture2D> eye = loadTexture(dir + "eye_albedo.webp", true);
        osg::ref_ptr<osg::Texture2D> teeth = loadTexture(dir + "teeth_albedo.webp", false);
        if (!albedo.valid() || !normal.valid() || !orm.valid() || !eye.valid() || !teeth.valid())
        {
            if (error) *error = "Missing compressed MHR textures in " + dir;
            return false;
        }
        _skinAlbedo = albedo; _skinNormal = normal; _skinOrm = orm;
        _eyeAlbedo = eye; _teethAlbedo = teeth;
        _defaultNormal = osgVerse::createDefaultTexture(osg::Vec4(0.5f, 0.5f, 1.0f, 1.0f));
        _defaultOrm = osgVerse::createDefaultTexture(osg::Vec4(1.0f, 0.5f, 0.0f, 1.0f));
        _skinProgram = createProgram();
        _cameraUniform = new osg::Uniform("CameraWorldPos", osg::Vec3(0.0f, 1.0f, 4.0f));
        _keyLightUniform = new osg::Uniform("KeyLightDir", osg::Vec3(-0.40f, 0.72f, 0.62f));
        _loaded = true;
        osg::Timer_t t1 = osg::Timer::instance()->tick();
        _loadMs = osg::Timer::instance()->delta_m(t0, t1);
        return true;
    }

    void MhrMaterialLibrary::bindDefaultTextures(osg::StateSet* ss)
    {
        ss->setTextureAttributeAndModes(0, _skinAlbedo.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(1, _skinNormal.get(), osg::StateAttribute::ON);
        ss->setTextureAttributeAndModes(2, _skinOrm.get(), osg::StateAttribute::ON);
        ss->addUniform(new osg::Uniform("AlbedoMap", 0));
        ss->addUniform(new osg::Uniform("NormalMap", 1));
        ss->addUniform(new osg::Uniform("OrmMap", 2));
        ss->addUniform(_cameraUniform.get());
        ss->addUniform(_keyLightUniform.get());
        ss->addUniform(new osg::Uniform("RoughnessScale", 1.0f));
        ss->addUniform(new osg::Uniform("NormalScale", 0.55f));
        ss->addUniform(new osg::Uniform("WrapAmount", 0.22f));
        ss->setAttributeAndModes(_skinProgram.get(), osg::StateAttribute::ON);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    }

    void MhrMaterialLibrary::bindMaterial(osg::StateSet* ss, int kind)
    {
        if (!ss || !_loaded) return;
        bindDefaultTextures(ss);
        if (kind == MHR_MATERIAL_EYE)
        {
            ss->setTextureAttributeAndModes(0, _eyeAlbedo.get(), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(1, _defaultNormal.get(), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(2, _defaultOrm.get(), osg::StateAttribute::ON);
            if (osg::Uniform* u = ss->getUniform("RoughnessScale")) u->set(0.22f);
            if (osg::Uniform* u = ss->getUniform("WrapAmount")) u->set(0.10f);
            if (osg::Uniform* u = ss->getUniform("NormalScale")) u->set(0.0f);
        }
        else if (kind == MHR_MATERIAL_TEETH)
        {
            ss->setTextureAttributeAndModes(0, _teethAlbedo.get(), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(1, _defaultNormal.get(), osg::StateAttribute::ON);
            ss->setTextureAttributeAndModes(2, _defaultOrm.get(), osg::StateAttribute::ON);
            if (osg::Uniform* u = ss->getUniform("RoughnessScale")) u->set(0.55f);
            if (osg::Uniform* u = ss->getUniform("WrapAmount")) u->set(0.15f);
            if (osg::Uniform* u = ss->getUniform("NormalScale")) u->set(0.0f);
        }
    }

    osg::StateSet* MhrMaterialLibrary::createMaterialStateSet(int kind)
    {
        osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
        if (_loaded) bindMaterial(ss.get(), kind);
        return ss.release();
    }

    void MhrMaterialLibrary::applyRenderMode(osg::StateSet* ss, int mode)
    {
        if (!ss) return;
        if (mode == MHR_RENDER_TEXTURED && _loaded)
        {
            ss->removeAttribute(osg::StateAttribute::POLYGONMODE);
            bindDefaultTextures(ss);
            return;
        }
        // Clay or wireframe: remove the shader program and texture maps, keep the
        // fixed-pipeline material already attached by createMhrPlayer().
        ss->removeAttribute(osg::StateAttribute::PROGRAM);
        for (int unit = 0; unit < 3; ++unit)
        {
            ss->removeTextureAttribute(unit, osg::StateAttribute::TEXTURE);
            ss->setTextureMode(unit, GL_TEXTURE_2D, osg::StateAttribute::OFF);
        }
        ss->removeUniform("AlbedoMap"); ss->removeUniform("NormalMap"); ss->removeUniform("OrmMap");
        ss->removeUniform("CameraWorldPos"); ss->removeUniform("KeyLightDir");
        ss->removeUniform("RoughnessScale"); ss->removeUniform("NormalScale"); ss->removeUniform("WrapAmount");
        ss->setMode(GL_LIGHTING, osg::StateAttribute::ON);
        if (mode == MHR_RENDER_WIREFRAME)
        {
            osg::ref_ptr<osg::PolygonMode> pm = new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK,
                                                                     osg::PolygonMode::LINE);
            ss->setAttributeAndModes(pm.get(), osg::StateAttribute::ON);
        }
        else ss->removeAttribute(osg::StateAttribute::POLYGONMODE);
    }

    void MhrMaterialLibrary::setCameraWorldPosition(const osg::Vec3& position)
    {
        if (_cameraUniform.valid()) _cameraUniform->set(position);
    }

    osg::Texture2D* MhrMaterialLibrary::getTexture(int kind, int slot) const
    {
        if (kind == MHR_MATERIAL_EYE && slot == 0) return _eyeAlbedo.get();
        if (kind == MHR_MATERIAL_TEETH && slot == 0) return _teethAlbedo.get();
        if (kind == MHR_MATERIAL_SKIN)
        {
            if (slot == 0) return _skinAlbedo.get();
            if (slot == 1) return _skinNormal.get();
            if (slot == 2) return _skinOrm.get();
        }
        return NULL;
    }
}

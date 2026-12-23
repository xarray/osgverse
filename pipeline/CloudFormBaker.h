#ifndef OSGVERSE_PIPELINE_CLOUDFORMBAKER_H
#define OSGVERSE_PIPELINE_CLOUDFORMBAKER_H

#include <string>
#include <vector>

namespace osgVerse
{
    /** Description of a seeded volumetric cloud formation. The layout follows the
        cloud-lab experiment: a box of a few km with a family-specific ellipsoid recipe
        and a structure kind shared by the bake and the shader. */
    struct CloudFormDesc
    {
        int kind;            // structure kind baked into the distance/light fields (0..7)
        int recipe;          // ellipsoid recipe used to seed the form (may differ from kind)
        float span[3];       // box size in kilometres (x, y, z); y is up
        float center;        // box centre altitude in kilometres (local space)
        float extinction;    // default extinction coefficient per kilometre
        float erosion;       // default edge erosion amount
        float focus[3];      // authored point of interest in kilometres
        float distance;      // authored camera distance in kilometres
        float pitch;         // authored camera pitch in radians
        float fov;           // authored vertical field of view in degrees
        const char* name;

        CloudFormDesc();
    };

    /** Coarse ellipsoidal distance field (R8) splatted from a recipe. */
    struct CloudFormVolume
    {
        int width, height, depth;
        std::vector<unsigned char> data;   // x fastest, then y, then z (R8)
        float offset[3];                   // random seed offsets used by the shader noise
        std::vector<float> lobes;          // x, y, z, rx, ry, rz, blend for every puff

        CloudFormVolume() : width(0), height(0), depth(0)
        { offset[0] = offset[1] = offset[2] = 0.0f; }
    };

    /** One mip level of the baked density field (RG8: R = signed distance, G = mask). */
    struct CloudFormFieldLevel
    {
        int width, height, depth;
        std::vector<unsigned char> data;
        CloudFormFieldLevel() : width(0), height(0), depth(0) {}
    };

    /** One mip level of the baked lighting cache (RGBA8: optical depth, open sky,
        illuminated mass, lower hemisphere visibility). */
    struct CloudFormLightLevel
    {
        int width, height, depth;
        std::vector<unsigned char> data;
        CloudFormLightLevel() : width(0), height(0), depth(0) {}
    };

    /** Repeatable 3D cellular noise tile: R = fBm, GBA = Worley at increasing frequencies. */
    struct CloudFormCellNoise
    {
        int size;
        std::vector<unsigned char> data;
        CloudFormCellNoise() : size(0) {}
    };

    struct CloudFormBakeResult
    {
        CloudFormDesc desc;
        unsigned int seed;
        float erosion;
        CloudFormVolume form;
        std::vector<CloudFormFieldLevel> fieldLevels;
        std::vector<CloudFormLightLevel> lightLevels;

        CloudFormBakeResult() : seed(0), erosion(1.38f) {}
    };

    /** Preset lookup by CloudLayerSettings::Type numeric value. */
    CloudFormDesc getCloudFormDesc(int type);

    /** Bake the repeatable cell noise tile once (size 96 matches the reference look). */
    void generateCloudFormCellNoise(CloudFormCellNoise& noise, int size = 96);

    /** Splat the seeded ellipsoid recipe of desc into a coarse distance field. */
    void bakeCloudFormScaffold(unsigned int seed, const CloudFormDesc& desc,
                               CloudFormVolume& out);

    /** Bake the dense eroded density field, including its CPU mip chain. */
    void bakeCloudFormField(const CloudFormVolume& form, const CloudFormCellNoise& cells,
                            const CloudFormDesc& desc, float erosion,
                            int width, int height, int depth,
                            std::vector<CloudFormFieldLevel>& out);

    /** Bake the view-independent lighting cache along the given local (x right, y up,
        z forward) sun direction. Uses the density field mip chain for the AO cones. */
    void bakeCloudFormLight(const std::vector<CloudFormFieldLevel>& fieldLevels,
                            const CloudFormDesc& desc, float erosion, float extinction,
                            const float sunDir[3], int width, int height, int depth,
                            std::vector<CloudFormLightLevel>& out);

    /** Recommended bake resolutions for a CloudRenderSettings::Quality value. */
    void getCloudFormFieldSize(int quality, int& width, int& height, int& depth);
    void getCloudFormLightSize(int quality, int& width, int& height, int& depth);
}
#endif

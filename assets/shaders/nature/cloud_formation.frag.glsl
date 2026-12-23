#include "cloud_formation.module.glsl"

VERSE_FS_IN vec4 texCoord;
VERSE_FS_OUT vec4 fragColor;

void main()
{
    vec3 scattered; float transmittance, startDistance; vec3 frontPoint;
    cloudFormationRaymarch(texCoord.xy, scattered, transmittance, startDistance, frontPoint);
    fragColor = vec4(scattered, transmittance);
    VERSE_FS_FINAL(fragColor);
}

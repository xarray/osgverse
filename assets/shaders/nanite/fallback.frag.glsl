// Simple two-sided headlight shading for the no-compute nanite fallback path.
uniform vec3 lightDir;
uniform float shadeMix;

VERSE_FS_IN vec3 normalInEye;
VERSE_FS_IN vec4 vertexColor;
VERSE_FS_IN vec2 texCoord;
VERSE_FS_OUT vec4 fragData;

void main()
{
    float dTerm = abs(dot(normalize(normalInEye), normalize(lightDir)));
    float shade = mix(1.0, 0.35 + 0.65 * dTerm, shadeMix);
    fragData = vec4(vertexColor.rgb * shade, vertexColor.a);
    VERSE_FS_FINAL(fragData);
}

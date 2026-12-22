// Minimal two-sided headlight fragment shader for the forward-only instancing example.
uniform vec3 lightDir;
uniform vec4 baseColor;

VERSE_FS_IN vec3 eyeNormal;
VERSE_FS_OUT vec4 fragData;

void main()
{
    float dTerm = abs(dot(normalize(eyeNormal), normalize(lightDir)));
    float shade = 0.35 + 0.65 * dTerm;
    fragData = vec4(baseColor.rgb * shade, baseColor.a);
    VERSE_FS_FINAL(fragData);
}

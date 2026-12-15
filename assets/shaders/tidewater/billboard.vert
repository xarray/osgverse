#version 330

uniform mat4 osg_ModelViewProjectionMatrix;
uniform float lodNear;

// osg_Vertex carries the unit-square corner; the two custom attributes carry the palm. One draw
// call covers the whole belt.
in vec3 osg_Vertex;
in vec3 aCenter;
in vec4 aParams;      // (halfWidth, heightSpan, bottomOffset, variant)

out vec2 vUv;
out vec3 vWorld;
out float vVariant;

void main()
{
    // The fade band is shared with the mesh: the mesh starts dissolving at 0.78 * lodNear, so the
    // billboard has to be alive from there on.
    if (lodNear > 0.0 && length(eyePos - aCenter) < lodNear * 0.78)
    {
        vUv = vec2(0.0);
        vWorld = aCenter;
        vVariant = 0.0;
        gl_Position = vec4(0.0, 0.0, 4.0, 1.0);
        return;
    }

    // Cylindrical billboard: yaw towards the eye, stay vertical. These palms are near radially
    // symmetric crowns, so one captured view per variant reads correctly from any azimuth.
    vec2 f = eyePos.xy - aCenter.xy;
    float fl = length(f);
    vec2 fwd = (fl > 1e-4) ? f / fl : vec2(1.0, 0.0);
    vec2 right = vec2(fwd.y, -fwd.x);

    vec3 wp = aCenter;
    wp.xy += right * ((osg_Vertex.x * 2.0 - 1.0) * aParams.x);
    wp.z += aParams.z + osg_Vertex.y * aParams.y;

    vUv = osg_Vertex.xy;
    vWorld = wp;
    vVariant = aParams.w;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(wp, 1.0);
}

#version 330

// Props (pier, huts, boats): plain vertex-coloured geometry with a procedural grain. The pier is
// the one object in the frame that is close enough for its material to read, so it gets a real
// grain and per-plank tone instead of a flat colour.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec3 vUv;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vColor = osg_Color;
    // x = metres along the board, y = metres across it, z = material id (0 wood, 1 paint, 2 roof)
    vUv = osg_MultiTexCoord0.xyz;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}

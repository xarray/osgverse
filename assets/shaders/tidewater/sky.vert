#version 330

uniform mat4 osg_ModelViewProjectionMatrix;
uniform mat4 osg_ModelViewMatrix;
uniform vec2 twNightCloudShift;   // night-only cloud sampling tilt, vec2(tan(yaw), tan(pitch)); faded in main

in vec3 osg_Vertex;

out vec3 vDir;
out vec3 vCloudDir;

void main()
{
    vDir = osg_Vertex;
    // Wave 16 (night7): camera-relative tilt of the ray used for the cloud march only. The dome
    // follows the eye with a pure translation, so osg_ModelViewMatrix's rotation maps world to
    // view; in view space the screen tangents are (x/-z, y/-z), so adding s.x to x/-z shifts the
    // sampled pattern right by tan(s.x), adding s.y shifts it down. The world direction is then
    // brought back with the transpose (R^-1). twNightCloudShift is zero for day and sunset.
    vec3 vd = mat3(osg_ModelViewMatrix) * normalize(osg_Vertex);
    vec3 vd2 = vec3(vd.x + twNightCloudShift.x * vd.z,
                    vd.y + twNightCloudShift.y * vd.z, vd.z);
    vCloudDir = normalize(transpose(mat3(osg_ModelViewMatrix)) * normalize(vd2));
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}

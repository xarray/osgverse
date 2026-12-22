#version 330

uniform vec3 eyePos;
uniform vec3 fogColor;
uniform float fogDensity;

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
out vec4 fragColor;

void main()
{
    float d = length(eyePos - vWorld);
    float fog = 1.0 - exp(-fogDensity * fogDensity * d * d);
    // red   = fract(|eyePos| / 100)  -> 0.65 when the eye is ~65 m from the origin
    // green = fog factor             -> saturated white means "fully fogged"
    // blue  = fract(d / 1000)        -> fragment distance in km
    fragColor = vec4(fract(length(eyePos) / 100.0), fog, fract(d / 1000.0), 1.0);
}

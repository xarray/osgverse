#version 330

in vec3 vWorld;
in vec4 vColor;

out vec4 fragColor;

void main()
{
    // Unmistakable flat magenta so any drawable that reaches the screen is obvious.
    fragColor = vec4(1.0, 0.0, 1.0, 1.0);
}

#version 330

in vec4 vColor;
out vec4 fragColor;

void main()
{
    // Raw vertex colour, no lighting and no tone mapping: shows exactly what the
    // osg_Color attribute delivered.
    fragColor = vec4(vColor.rgb, 1.0);
}

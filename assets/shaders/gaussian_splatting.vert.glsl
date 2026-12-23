#extension GL_EXT_draw_instanced : enable
#extension GL_EXT_gpu_shader4 : enable
#pragma import_defines(USE_INSTANCING, USE_INSTANCING_TEX, USE_INSTANCING_TEX2D, FULL_SH, CUSTOMIZED_TEX)
// Vertex-stage texture fetch with an explicit LOD: WGSL forbids derivative-based
// textureSample() in the vertex pipeline, while textureLod() maps to
// textureSampleLevel() (needed by the WebGPU/GLES3 back-end).
#if defined(USE_INSTANCING_TEX2D) && defined(VERSE_GLES3)
#   define VERSE_VS_TEX2D(t, uv) textureLod(t, uv, 0.0)
#else
#   define VERSE_VS_TEX2D(t, uv) VERSE_TEX2D(t, uv)
#endif
#if defined(VERSE_GLES2)
precision highp sampler2D;
#endif

uniform mat4 osg_ViewMatrixInverse;
uniform vec2 NearFarPlanes, InvScreenResolution;
// x: rendering mode, y: max quad radius in sigma (<= 0 means 3.0), z: alpha cutoff
uniform vec3 GaussianParameters;
#if defined(CUSTOMIZED_TEX)
void customizeColorChanging(inout vec4 color, vec4 param)
{
    if (param.a > 1.5) color.rgb += param.rgb;
    else if (param.a > 0.5) color.rgb = param.rgb;
}

# if defined(USE_INSTANCING)
#   if defined(USE_INSTANCING_TEX2D)
uniform sampler2D ParamTexture;
void customizeColor(inout vec4 color, in int index, in vec2 uvIndex)
{ customizeColorChanging(color, VERSE_VS_TEX2D(ParamTexture, uvIndex)); }
#   else
uniform samplerBuffer ParamTexture;
void customizeColor(inout vec4 color, in int index, in vec2 uvIndex)
{ customizeColorChanging(color, texelFetch(ParamTexture, index)); }
#   endif
# else  // geometry shader
VERSE_VS_IN vec4 osg_CustomData;
void customizeColor(inout vec4 color, in int index, in vec2 uvIndex)
{ customizeColorChanging(color, osg_CustomData); }
# endif

#else
void customizeColor(inout vec4 color, in int index, in vec2 uvIndex) {}
#endif

#if defined(USE_INSTANCING)
#  if defined(USE_INSTANCING_TEX)
uniform samplerBuffer CoreTexture0, CoreTexture1, CoreTexture2, CoreTexture3;
#  elif defined(USE_INSTANCING_TEX2D)
uniform sampler2D CoreTexture0, CoreTexture1, CoreTexture2, CoreTexture3;
uniform vec2 TextureSize;
#  else
struct ShcoefData
{
    uvec2 rgb0; uvec2 rgb1; uvec2 rgb2; uvec2 rgb3; uvec2 rgb4;
    uvec2 rgb5; uvec2 rgb6; uvec2 rgb7; uvec2 rgb8; uvec2 rgb9;
    uvec2 rgb10; uvec2 rgb11; uvec2 rgb12; uvec2 rgb13; uvec2 rgb14;
};
layout(std430, binding = 0) restrict readonly buffer CorePosBuffer { vec4 corePos[]; };
layout(std430, binding = 1) restrict readonly buffer CoreCov0Buffer { uvec2 coreCov0[]; };
layout(std430, binding = 2) restrict readonly buffer CoreCov1Buffer { uvec2 coreCov1[]; };
layout(std430, binding = 3) restrict readonly buffer CoreCov2Buffer { uvec2 coreCov2[]; };
layout(std430, binding = 4) restrict readonly buffer ShcoefBuffer { ShcoefData shcoef[]; };

vec4 unpackHalf4(uvec2 v)
{
    vec2 lo = unpackHalf2x16(v.x);  // x, y
    vec2 hi = unpackHalf2x16(v.y);  // z, w
    return vec4(lo.x, lo.y, hi.x, hi.y);
}
#  endif

#if defined(VERSE_GLES2)
VERSE_VS_IN float osg_UserIndex;
#else
VERSE_VS_IN uint osg_UserIndex;
#endif
VERSE_VS_OUT vec4 color, invCovariance;
VERSE_VS_OUT vec2 center2D;
#else
VERSE_VS_IN vec4 osg_Covariance0, osg_Covariance1;// , osg_Covariance2;
VERSE_VS_IN vec4 osg_R_SH0, osg_G_SH0, osg_B_SH0;
VERSE_VS_IN vec4 osg_R_SH1, osg_G_SH1, osg_B_SH1;
VERSE_VS_IN vec4 osg_R_SH2, osg_G_SH2, osg_B_SH2;
VERSE_VS_IN vec4 osg_R_SH3, osg_G_SH3, osg_B_SH3;

VERSE_VS_OUT vec4 color_gs, covariance_gs;
VERSE_VS_OUT vec2 center2D_gs;
#endif

mat3 computeRotationMat3(in vec4 q)
{
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float x2 = x + x, y2 = y + y, z2 = z + z;
    float xx = x * x2, xy = x * y2, xz = x * z2;
    float yy = y * y2, yz = y * z2, zz = z * z2;
    float wx = w * x2, wy = w * y2, wz = w * z2;
    return mat3(1.0 - (yy + zz), xy + wz, xz - wy,
                xy - wz, 1.0 - (xx + zz), yz + wx,
                xz + wy, yz - wx, 1.0 - (xx + yy));
}

mat3 transposeMat3(in mat3 m)
{
    return mat3(m[0][0], m[1][0], m[2][0],
                m[0][1], m[1][1], m[2][1],
                m[0][2], m[1][2], m[2][2]);
}

mat3 computeCovariance(in vec3 scale, in vec4 quat)
{
    mat3 S2 = mat3(scale.x * scale.x, 0.0, 0.0,
                   0.0, scale.y * scale.y, 0.0,
                   0.0, 0.0, scale.z * scale.z);
    mat3 R = computeRotationMat3(quat);
    mat3 Rt = transposeMat3(R);
    return R * (S2 * Rt);
}

vec3 computeRadianceFromSH(in vec3 v, in vec3 baseColor)
{
#ifdef FULL_SH
    float b[16];
#else
    float b[4];
#endif
    float vx2 = v.x * v.x;
    float vy2 = v.y * v.y;
    float vz2 = v.z * v.z;

    float k1 = 0.4886025119029199;  // first order (/ (sqrt 3.0) (* 2 (sqrt pi)))
    b[0] = 0.28209479177387814;     // zeroth order (/ 1.0 (* 2.0 (sqrt pi)))
    b[1] = -k1 * v.y; b[2] = k1 * v.z; b[3] = -k1 * v.x;

#ifdef FULL_SH
    // second order
    float k2 = 1.0925484305920792;   // (/ (sqrt 15.0) (* 2 (sqrt pi)))
    float k3 = 0.31539156525252005;  // (/ (sqrt 5.0) (* 4 (sqrt  pi)))
    float k4 = 0.5462742152960396;   // (/ (sqrt 15.0) (* 4 (sqrt pi)))
    b[4] = k2 * v.y * v.x;
    b[5] = -k2 * v.y * v.z;
    b[6] = k3 * (3.0 * vz2 - 1.0);
    b[7] = -k2 * v.x * v.z;
    b[8] = k4 * (vx2 - vy2);

    // third order
    float k5 = 0.5900435899266435;  // (/ (* (sqrt 2) (sqrt 35)) (* 8 (sqrt pi)))
    float k6 = 2.8906114426405543;  // (/ (sqrt 105) (* 2 (sqrt pi)))
    float k7 = 0.4570457994644658;  // (/ (* (sqrt 2) (sqrt 21)) (* 8 (sqrt pi)))
    float k8 = 0.37317633259011546; // (/ (sqrt 7) (* 4 (sqrt pi)))
    float k9 = 1.4453057213202771;  // (/ (sqrt 105) (* 4 (sqrt pi)))
    b[9] = -k5 * v.y * (3.0 * vx2 - vy2);
    b[10] = k6 * v.y * v.x * v.z;
    b[11] = -k7 * v.y * (5.0 * vz2 - 1.0);
    b[12] = k8 * v.z * (5.0 * vz2 - 3.0);
    b[13] = -k7 * v.x * (5.0 * vz2 - 1.0);
    b[14] = k9 * v.z * (vx2 - vy2);
    b[15] = -k5 * v.x * (vx2 - 3.0 * vy2);

#  if defined(USE_INSTANCING)
    ShcoefData shData = shcoef[uint(osg_UserIndex)];
    vec4 sh_rgb0 = unpackHalf4(shData.rgb0), sh_rgb1 = unpackHalf4(shData.rgb1),
         sh_rgb2 = unpackHalf4(shData.rgb2), sh_rgb3 = unpackHalf4(shData.rgb3), sh_rgb4 = unpackHalf4(shData.rgb4);
    vec4 sh_rgb5 = unpackHalf4(shData.rgb5), sh_rgb6 = unpackHalf4(shData.rgb6),
         sh_rgb7 = unpackHalf4(shData.rgb7), sh_rgb8 = unpackHalf4(shData.rgb8), sh_rgb9 = unpackHalf4(shData.rgb9);
    vec4 sh_rgb10 = unpackHalf4(shData.rgb10), sh_rgb11 = unpackHalf4(shData.rgb11),
         sh_rgb12 = unpackHalf4(shData.rgb12), sh_rgb13 = unpackHalf4(shData.rgb13), sh_rgb14 = unpackHalf4(shData.rgb14);

    float re = (b[0] * baseColor.x + b[1] * sh_rgb0.x + b[2] * sh_rgb1.x + b[3] * sh_rgb2.x +
                b[4] * sh_rgb3.x + b[5] * sh_rgb4.x + b[6] * sh_rgb5.x + b[7] * sh_rgb6.x +
                b[8] * sh_rgb7.x + b[9] * sh_rgb8.x + b[10] * sh_rgb9.x + b[11] * sh_rgb10.x +
                b[12] * sh_rgb11.x + b[13] * sh_rgb12.x + b[14] * sh_rgb13.x + b[15] * sh_rgb14.x);
    float gr = (b[0] * baseColor.y + b[1] * sh_rgb0.y + b[2] * sh_rgb1.y + b[3] * sh_rgb2.y +
                b[4] * sh_rgb3.y + b[5] * sh_rgb4.y + b[6] * sh_rgb5.y + b[7] * sh_rgb6.y +
                b[8] * sh_rgb7.y + b[9] * sh_rgb8.y + b[10] * sh_rgb9.y + b[11] * sh_rgb10.y +
                b[12] * sh_rgb11.y + b[13] * sh_rgb12.y + b[14] * sh_rgb13.y + b[15] * sh_rgb14.y);
    float bl = (b[0] * baseColor.z + b[1] * sh_rgb0.z + b[2] * sh_rgb1.z + b[3] * sh_rgb2.z +
                b[4] * sh_rgb3.z + b[5] * sh_rgb4.z + b[6] * sh_rgb5.z + b[7] * sh_rgb6.z +
                b[8] * sh_rgb7.z + b[9] * sh_rgb8.z + b[10] * sh_rgb9.z + b[11] * sh_rgb10.z +
                b[12] * sh_rgb11.z + b[13] * sh_rgb12.z + b[14] * sh_rgb13.z + b[15] * sh_rgb14.z);
#  else
    float re = (b[0] * baseColor.x + b[1] * osg_R_SH0.y + b[2] * osg_R_SH0.z + b[3] * osg_R_SH0.w +
                b[4] * osg_R_SH1.x + b[5] * osg_R_SH1.y + b[6] * osg_R_SH1.z + b[7] * osg_R_SH1.w +
                b[8] * osg_R_SH2.x + b[9] * osg_R_SH2.y + b[10] * osg_R_SH2.z + b[11] * osg_R_SH2.w +
                b[12] * osg_R_SH3.x + b[13] * osg_R_SH3.y + b[14] * osg_R_SH3.z + b[15] * osg_R_SH3.w);
    float gr = (b[0] * baseColor.y + b[1] * osg_G_SH0.y + b[2] * osg_G_SH0.z + b[3] * osg_G_SH0.w +
                b[4] * osg_G_SH1.x + b[5] * osg_G_SH1.y + b[6] * osg_G_SH1.z + b[7] * osg_G_SH1.w +
                b[8] * osg_G_SH2.x + b[9] * osg_G_SH2.y + b[10] * osg_G_SH2.z + b[11] * osg_G_SH2.w +
                b[12] * osg_G_SH3.x + b[13] * osg_G_SH3.y + b[14] * osg_G_SH3.z + b[15] * osg_G_SH3.w);
    float bl = (b[0] * baseColor.z + b[1] * osg_B_SH0.y + b[2] * osg_B_SH0.z + b[3] * osg_B_SH0.w +
                b[4] * osg_B_SH1.x + b[5] * osg_B_SH1.y + b[6] * osg_B_SH1.z + b[7] * osg_B_SH1.w +
                b[8] * osg_B_SH2.x + b[9] * osg_B_SH2.y + b[10] * osg_B_SH2.z + b[11] * osg_B_SH2.w +
                b[12] * osg_B_SH3.x + b[13] * osg_B_SH3.y + b[14] * osg_B_SH3.z + b[15] * osg_B_SH3.w);
#  endif
#else
    float re = b[0] * baseColor.x, gr = b[0] * baseColor.y, bl = b[0] * baseColor.z;
#endif
    return vec3(0.5, 0.5, 0.5) + vec3(re, gr, bl);
}

#if defined(USE_INSTANCING)
mat2 inverseMat2(mat2 m)
{
    float det = m[0][0] * m[1][1] - m[0][1] * m[1][0]; mat2 inv;
    inv[0][0] = m[1][1] / det; inv[0][1] = -m[0][1] / det;
    inv[1][0] = -m[1][0] / det; inv[1][1] = m[0][0] / det;
    return inv;
}

vec4 computeExtens2D(in float k, in mat2 cov2D, out vec4 cov2Dinv4)
{
    mat2 cov2Dinv = inverseMat2(cov2D);
    cov2Dinv4 = vec4(cov2Dinv[0], cov2Dinv[1]);

    // compute 2d extents for the splat, using covariance matrix ellipse (https://cookierobotics.com/007/)
    float a = cov2D[0][0], b = cov2D[0][1], c = cov2D[1][1];
    float apco2 = (a + c) / 2.0, amco2 = (a - c) / 2.0;
    float term = sqrt(amco2 * amco2 + b * b);
    float maj = apco2 + term, min = apco2 - term;

    float theta = (b == 0.0) ? ((a >= c) ? 0.0 : radians(90.0)) : atan(maj - a, b);
    float r1 = k * sqrt(maj), r2 = k * sqrt(min);
    vec2 majAxis = vec2(r1 * cos(theta), r1 * sin(theta));
    vec2 minAxis = vec2(r2 * cos(theta + radians(90.0)), r2 * sin(theta + radians(90.0)));
    return vec4(majAxis, minAxis);
}
#endif

mat3 computeJacobian(in mat4 projMat, in vec4 eyeVertex, in float invW, in float invH)
{
    // J is the jacobian of the projection and viewport transformations.
    // this is an affine approximation of the real projection.
    float FAR_NEAR = NearFarPlanes.y - NearFarPlanes.x, eyeZsq = eyeVertex.z * eyeVertex.z;
    float SX = projMat[0][0], SY = projMat[1][1], WZ = projMat[3][2];
    float jsx = -(SX * invW) / (2.0 * eyeVertex.z);
    float jsy = -(SY * invH) / (2.0 * eyeVertex.z);
    float jtx = (SX * eyeVertex.x * invW) / (2.0 * eyeZsq);
    float jty = (SY * eyeVertex.y * invH) / (2.0 * eyeZsq);
    float jtz = (FAR_NEAR * WZ) / (2.0 * eyeZsq);
    return mat3(vec3(jsx, 0.0, 0.0), vec3(0.0, jsy, 0.0), vec3(jtx, jty, jtz));
}

void main()
{
    int index = 0; vec2 paramUV = vec2(0.0);
#if defined(USE_INSTANCING)
#  if defined(USE_INSTANCING_TEX)
    index = int(osg_UserIndex);
    vec4 posAlpha = texelFetch(CoreTexture0, index);
    vec4 cov0 = texelFetch(CoreTexture1, index);
    vec4 cov1 = texelFetch(CoreTexture2, index);
    vec4 cov2 = texelFetch(CoreTexture3, index);
#  elif defined(USE_INSTANCING_TEX2D)
    float r = float(osg_UserIndex) / TextureSize.x;
    float c = floor(r) / TextureSize.y; paramUV = vec2(fract(r), c);
    vec4 posAlpha = VERSE_VS_TEX2D(CoreTexture0, paramUV);
    vec4 cov0 = VERSE_VS_TEX2D(CoreTexture1, paramUV);
    vec4 cov1 = VERSE_VS_TEX2D(CoreTexture2, paramUV);
    vec4 cov2 = VERSE_VS_TEX2D(CoreTexture3, paramUV);
#  else
    index = int(osg_UserIndex);
    vec4 posAlpha = corePos[index];
    vec4 cov0 = unpackHalf4(coreCov0[index]), cov1 = unpackHalf4(coreCov1[index]),
         cov2 = unpackHalf4(coreCov2[index]);
#  endif
    vec4 eyeVertex = VERSE_MATRIX_MV * vec4(posAlpha.xyz, 1.0);
    vec3 baseColor = vec3(cov0.w, cov1.w, cov2.w);
    float alpha = posAlpha.w;
#else
    vec4 eyeVertex = VERSE_MATRIX_MV * vec4(osg_Vertex.xyz, 1.0);
    vec3 baseColor = vec3(osg_R_SH0.x, osg_G_SH0.x, osg_B_SH0.x);
    float alpha = osg_Covariance0.w;
#endif

    mat3 V = mat3(0.0001, 0.0, 0.0, 0.0, 0.0001, 0.0, 0.0, 0.0, 0.0001);
    if (GaussianParameters.x < 0.5)
    {
#if defined(USE_INSTANCING)
        //V = mat3(cov0.xyz, cov1.xyz, cov2.xyz);
        V = computeCovariance(cov0.xyz, vec4(cov1.xyz, cov2.x));
#else
        //V = mat3(osg_Covariance0.xyz, osg_Covariance1.xyz, osg_Covariance2.xyz);
        V = computeCovariance(osg_Covariance0.xyz, osg_Covariance1);
#endif
    }
    
    // combine the affine transforms of W (viewMat) and J (approx of viewportMat * projMat)
    // using the fact that the new transformed covariance matrix V_Prime = JW * V * (JW)^T
    float WIDTH = 1.0 / InvScreenResolution.x, HEIGHT = 1.0 / InvScreenResolution.y;
    mat3 J = computeJacobian(VERSE_MATRIX_P, eyeVertex, WIDTH, HEIGHT);
    mat3 W = mat3(VERSE_MATRIX_MV); mat3 JW = J * W; mat3 V_prime = JW * V * transpose(JW);

    mat2 cov2D = mat2(V_prime);  // 'project' the 3D covariance matrix onto xy plane
    float X0 = 0.0, Y0 = 0.0;  // viewport X & Y... FIXME: always 0?
    vec4 proj = VERSE_MATRIX_P * eyeVertex;
    cov2D[0][0] += 0.3; cov2D[1][1] += 0.3;  // The convolution of a gaussian with another is the sum of their
                                             // covariance matrices, apply a low-pass filter for antialiasing
    
#if defined(USE_INSTANCING)
    vec4 covariance = vec4(cov2D[0], cov2D[1]);
    center2D = vec2(proj.x / proj.w, proj.y / proj.w);
    center2D.x = 0.5 * (WIDTH + (center2D.x * WIDTH) + (2.0 * X0));
    center2D.y = 0.5 * (HEIGHT + (center2D.y * HEIGHT) + (2.0 * Y0));
#else
    covariance_gs = vec4(cov2D[0], cov2D[1]);
    center2D_gs = vec2(proj.x / proj.w, proj.y / proj.w);
    center2D_gs.x = 0.5 * (WIDTH + (center2D_gs.x * WIDTH) + (2.0 * X0));
    center2D_gs.y = 0.5 * (HEIGHT + (center2D_gs.y * HEIGHT) + (2.0 * Y0));
#endif

    // compute radiance from SH
    vec3 eyeDirection = normalize(eyeVertex.xyz / eyeVertex.w);
    //vec3 direction = transpose(mat3(osg_ViewMatrixInverse)) * eyeDirection;
#if defined(USE_INSTANCING)
    vec3 ndcP = proj.xyz / proj.w;
    if (!(ndcP.z < -1.0 || ndcP.z > 1.0 || ndcP.x < -1.0 ||
          ndcP.x > 1.0 || ndcP.y < -1.0 || ndcP.y > 1.0))
    //if (!(ndcP.z < 0.25 || ndcP.x > 2.0 || ndcP.x < -2.0 || ndcP.y > 2.0 || ndcP.y < -2.0))
    {
        float peakOpacity = alpha, minVisibleAlpha = 1.0 / 255.0;
        float maxDist2 = -2.0 * log(minVisibleAlpha / peakOpacity);
        if (maxDist2 < 0.0) { gl_Position = vec4(0.0, 0.0, -10.0, 1.0); return; }

        float kMax = (GaussianParameters.y > 0.0) ? GaussianParameters.y : 3.0;
        float k = min(sqrt(maxDist2), kMax);  // use dynamic quad-size
        vec4 axes = computeExtens2D(k, cov2D, invCovariance);
        vec2 majAxis = axes.xy, minAxis = axes.zw;

        float projArea = length(majAxis) * length(minAxis);
        //if (projArea < 10.0) { gl_Position = vec4(0.0, 0.0, -10.0, 1.0); return; }
        if (projArea < 1.0 || (projArea < 4.0 && alpha < 0.5))
        { gl_Position = vec4(0.0, 0.0, -10.0, 1.0); return; }

        vec2 offset = majAxis * osg_Vertex.x + minAxis * osg_Vertex.y;
        offset.x *= (2.0 * InvScreenResolution.x) * proj.w;
        offset.y *= (2.0 * InvScreenResolution.y) * proj.w; proj.xy += offset;
    }
    else
        { gl_Position = vec4(0.0, 0.0, -10.0, 1.0); return; }
    
    color = vec4(computeRadianceFromSH(eyeDirection, baseColor), alpha);
    customizeColor(color, index, paramUV);
#else
    color_gs = vec4(computeRadianceFromSH(eyeDirection, baseColor), alpha);
    customizeColor(color_gs, int(0), vec2(0.0));
#endif
    gl_Position = proj;
}

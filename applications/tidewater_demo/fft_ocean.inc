// ============================================================================ FFT ocean
//
// Tessendorf / Horvath style ocean: a JONSWAP spectrum (with a directional spreading term and
// two independent wave systems, local wind sea + long swell) is sampled into a complex height
// field h0(k), evolved in time under the deep-water dispersion relation w = sqrt(g k), and then
// inverse-FFT'd into a displacement map. Three cascades of different tile sizes are packed into
// one texture array so the shader can mix long swell with short chop while every wavelength
// stays at a scale the grid can still resolve.
//
// The reference (dgreenheck/tidewater, src/ocean/OceanFFT.js) does this on the GPU with 256^2
// cascades. Here it runs on the CPU. M1: the grid is 256^2 like the reference (it used to be
// 128^2): the finest cascade's band is otherwise cut at an 11 cm wavelength, and the short-wave
// slope variance that produces the fine sun glitter and the whitecap Jacobian was missing with it.
// 4 cascades x 3 complex fields x 256^2 is about 12.5M butterflies per frame; TW_FFTLOG prints the
// measured CPU cost (see the timing block in updateFftOcean).

static const int FFT_N = 256;
static const int FFT_CASCADES = 4;
static const float FFT_G = 9.81f;

struct FftCpx
{
    float r, i;
    FftCpx() : r(0.0f), i(0.0f) {}
    FftCpx(float a, float b) : r(a), i(b) {}
};

static inline FftCpx fftMul(const FftCpx& a, const FftCpx& b)
{
    return FftCpx(a.r * b.r - a.i * b.i, a.r * b.i + a.i * b.r);
}

// Iterative radix-2 Cooley-Tukey. sign = -1 forward, +1 inverse; no 1/N scaling here because the
// caller applies it once to the whole 2D pass.
static void fft1D(FftCpx* a, int n, int sign)
{
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }

    for (int len = 2; len <= n; len <<= 1)
    {
        const int half = len >> 1;
        const float ang = (float)(2.0 * M_PI / len) * (float)sign;
        const FftCpx wl(std::cos(ang), std::sin(ang));
        for (int i = 0; i < n; i += len)
        {
            FftCpx w(1.0f, 0.0f);
            for (int j = 0; j < half; ++j)
            {
                const FftCpx u = a[i + j];
                const FftCpx v = fftMul(a[i + j + half], w);
                a[i + j] = FftCpx(u.r + v.r, u.i + v.i);
                a[i + j + half] = FftCpx(u.r - v.r, u.i - v.i);
                w = fftMul(w, wl);
            }
        }
    }
}

static void fft2DInverse(FftCpx* a, int n)
{
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
    for (int y = 0; y < n; ++y) fft1D(a + y * n, n, +1);

    // One scratch row per thread, reused across columns: the old code allocated a vector per
    // column (256 heap allocations per IFFT x 12 IFFTs per frame at 256^2), which dominated the
    // 256^2 cost. Parallelism lives inside a single team so the two passes do not each spawn one.
#ifdef _OPENMP
#pragma omp parallel
#endif
    {
        std::vector<FftCpx> c(n);
#ifdef _OPENMP
#pragma omp for schedule(static)
#endif
        for (int x = 0; x < n; ++x)
        {
            for (int y = 0; y < n; ++y) c[y] = a[(size_t)y * n + x];
            fft1D(c.data(), n, +1);
            for (int y = 0; y < n; ++y) a[(size_t)y * n + x] = c[y];
        }
    }
}

// A single wind-driven wave system: JONSWAP peakedness plus a fetch-dependent peak frequency.
struct WaveSystem
{
    float scale, directionRad, spreadBlend, swell;
    float windSpeed, fetchKm, peakEnhancement, shortWavesFade;
    float alpha, peakOmega;
};

// OceanFFT.js: the water depth the spectrum is built for. 500 m is the reference's default and is
// deep enough that only the very longest components feel the bottom.
static const float FFT_DEPTH = 500.0f;

// OceanFFT.dispersion: omega(k) with the finite-depth tanh term.
static float fftDispersion(float k)
{
    return std::sqrt(k * FFT_G * std::tanh(std::min(k * FFT_DEPTH, 20.0f)));
}

// OceanFFT.dispersionDerivative: d omega / d k. This is the Jacobian that turns the frequency
// spectrum into a wavenumber one -- without it every cascade is given the same energy regardless
// of how short its waves are, which is what made the 33 m tile carry half-metre waves.
static float fftDispersionDerivative(float k)
{
    const float kd = std::min(k * FFT_DEPTH, 20.0f);
    const float th = std::tanh(kd);
    const float ch = std::cosh(kd);
    return FFT_G * (FFT_DEPTH * k / (ch * ch) + th) / fftDispersion(k) * 0.5f;
}

// OceanFFT.tmaCorrection: the TMA shallow-water factor on the JONSWAP shape.
static float fftTmaCorrection(float omega)
{
    const float omegaH = omega * std::sqrt(FFT_DEPTH / FFT_G);
    const float a = omegaH * omegaH * 0.5f;
    const float b = 1.0f - std::pow(2.0f - omegaH, 2.0f) * 0.5f;
    if (omegaH <= 1.0f) return a;
    if (omegaH < 2.0f) return b;
    return 1.0f;
}

static float jonswapOmega(const WaveSystem& s, float omega)
{
    const float sigma = (omega <= s.peakOmega) ? 0.07f : 0.09f;
    const float d = omega - s.peakOmega;
    const float r = std::exp(-(d * d) / (2.0f * sigma * sigma * s.peakOmega * s.peakOmega));
    const float inv = 1.0f / std::max(omega, 1e-4f);
    const float po = s.peakOmega * inv;
    return s.scale * fftTmaCorrection(omega) * s.alpha * (FFT_G * FFT_G) * std::pow(inv, 5.0f)
           * std::exp(-1.25f * std::pow(po, 4.0f)) * std::pow(s.peakEnhancement, r);
}

// Polynomial fit used by the reference to normalise the cos^(2s) spreading lobe.
static float normalisationFactor(float s)
{
    const float s2 = s * s, s3 = s2 * s, s4 = s3 * s;
    const float lo = s4 * -0.000564f + s3 * 0.00776f - s2 * 0.044f + s * 0.192f + 0.163f;
    const float hi = s4 * -4.80e-08f + s3 * 1.07e-05f - s2 * 9.53e-04f + s * 5.90e-02f + 3.93e-01f;
    return (s < 5.0f) ? lo : hi;
}

static float directionSpectrum(const WaveSystem& s, float theta, float omega)
{
    const float ratio = omega / s.peakOmega;
    const float spreadPower = (omega > s.peakOmega)
                            ? (std::pow(std::fabs(ratio), -2.5f) * 9.77f)
                            : (std::pow(std::fabs(ratio), 5.0f) * 6.97f);
    const float sPow = spreadPower + std::tanh(std::min(ratio, 20.0f)) * 16.0f * s.swell * s.swell;
    const float dTheta = theta - s.directionRad;
    const float cosT = std::cos(dTheta);
    const float base = cosT * cosT * (2.0f / (float)M_PI) * ((cosT > 0.0f) ? 1.0f : 0.0f);
    const float cos2s = normalisationFactor(sPow) * std::pow(std::fabs(std::cos(dTheta * 0.5f)),
                                                             sPow * 2.0f);
    return base + (cos2s - base) * s.spreadBlend;
}

struct FftCascade
{
    float size;                       // tile edge in metres
    std::vector<FftCpx> h0;           // initial spectrum h0(k)
    std::vector<FftCpx> ht;           // evolved spectrum h(k,t)
    std::vector<FftCpx> work;         // scratch for the IFFT
    std::vector<float> dx, dy, dz;    // displacement fields, metres
    // Persistent whitecap foam, carried from frame to frame exactly like the reference's foam
    // storage buffer: generated where the surface compresses (J below the bias), then decaying, so
    // a whitecap leaves a trailing patch behind it instead of blinking on and off with the crest.
    std::vector<float> foam;
    float weight;                     // how much this cascade contributes to the shading
};

struct FftOcean
{
    std::vector<FftCascade> cascades;
    osg::ref_ptr<osg::Texture2DArray> texture;       // (Dx, Dy, Dz, foam)
    std::vector<osg::ref_ptr<osg::Image> > layers;   // one 2D image per cascade
    // (dDz/dx, dDz/dy, dDx/dx, dDy/dy): the slopes and the diagonal terms of the horizontal
    // displacement gradient. The fragment stage samples this per pixel, which is what gives the
    // reference its surface: normals that come from the spectrum itself rather than from a noise
    // function laid over the mesh.
    osg::ref_ptr<osg::Texture2DArray> derivTexture;
    std::vector<osg::ref_ptr<osg::Image> > derivLayers;
    float significantHeight;
    float gain = 1.0f;          // calibration gain, reused when the spectrum is rebuilt live
    // Tessendorf lambda. Applied here rather than in the vertex shader so the derivative texture
    // and the Jacobian describe the surface that is actually drawn.
    float choppiness = 0.92f;
    // Whitecap model, straight from OceanFFT.js. The panel drives foamBias / foamDecay from the
    // Whitecaps slider (see AppUI.whitecaps).
    float foamBias = 0.58f;
    float foamGain = 3.0f;
    float foamDecay = 0.35f;
    float foamAdd = 2.5f;
    double lastTime = 0.0;
    bool ready;
};

// OSG uploads the base level of an array texture from per-layer images but leaves the mip chain
// to the caller, and a texture whose min filter asks for mips that do not exist is INCOMPLETE:
// every sample comes back black. The sea takes its displacement, its normals and its foam from
// these two textures, so the whole surface went flat the moment the mip filter was switched on.
// Build the chain here, right after the upload.
class MipmappedArrayTexture : public osg::Texture2DArray
{
public:
    void apply(osg::State& state) const
    {
        osg::Texture2DArray::apply(state);
        if (getTextureObject(state.getContextID())) generateMipmap(state);
    }
};

static FftOcean g_ocean;

// initFftOcean runs one calibration frame, so it needs the update entry point up front.
static void updateFftOcean(FftOcean& ocean, float t);

// Sea state, in the units the panel uses. The reference exposes exactly these four as its
// "Sea state" folder (wind speed, wind direction, fetch, swell) and re-derives the spectrum from
// them, so the same four drive this one.
struct WaveParams
{
    float windSpeed = 7.0f;       // m/s, 10 m above the sea
    float directionDeg = 25.0f;   // direction the wind blows toward
    float fetchKm = 120.0f;
    float swell = 1.0f;           // multiplier on the long groundswell system
    float chop = 0.92f;
    float whitecaps = 0.5f;
};
static WaveParams g_waveParams;

// Re-derives h0 for every cascade. Split out of initFftOcean so the panel can rebuild the spectrum
// when the wind changes without reallocating the GPU textures.
static void buildSpectrum(FftOcean& ocean, const WaveParams& wp)
{
    for (size_t i = 0; i < ocean.cascades.size(); ++i)
        if (ocean.cascades[i].h0.empty()) return;      // not allocated yet

    WaveSystem sys[2];
    // Local wind sea: short fetch, choppy, freshly developed.
    sys[0].scale = 1.0f;  sys[0].windSpeed = wp.windSpeed;
    sys[0].directionRad = wp.directionDeg * (float)M_PI / 180.0f;
    sys[0].fetchKm = wp.fetchKm; sys[0].spreadBlend = 0.85f; sys[0].swell = 0.05f;
    // shortWavesFade: the reference's WaveSystem default is 0.01 (OceanFFT.js:47, local system at
    // :90 passes no fade so it inherits it). The old 0.05 damped the local wind sea at k > 20 rad/m
    // by exp(-(0.05 k)^2): 0.37 at 20, 0.02 at 40, 0.0003 at the finest cascade's top. That removed
    // the short ripples from cascade 3 entirely -- no fine glitter, no Jacobian tail, no whitecaps.
    sys[0].peakEnhancement = 3.3f; sys[0].shortWavesFade = 0.01f;
    // Long swell: heavy fetch, narrow spread, almost straight-line, low frequency.
    // 320 km of fetch instead of 1200: at 1200 km the swell peak lands on a 210 m wavelength,
    // and a 1 m wave spread over 210 m has a slope of 0.006 -- from a beach it is
    // indistinguishable from a flat plane. 320 km puts the peak near 95 m, which is the sort of
    // groundswell a shore break is actually made of and reads as height from eye level.
    // OceanFFT.js:91's swell system is (scale .48, wind 6, fetch 1200), which puts its peak at
    // ~209 m. Kept at the port's calibrated wind 7 / fetch 320 (~97 m): the reference's own sea is
    // NOT renormalised to a significant height, while this build calibrates the total variance to
    // Hs = 2 m (initFftOcean). With the 209 m swell taking most of that budget the local sea's
    // slope energy collapsed (sum(rmsSlope^2) 0.057 -> 0.023) and the sea went glassy; M1 measured
    // both. The long-wave band is the same either way; this is a documented deviation, not a
    // reference value (see tmp/m1/ocean.md).
    sys[1].scale = 0.50f * wp.swell; sys[1].windSpeed = wp.windSpeed;
    sys[1].directionRad = (wp.directionDeg - 20.0f) * (float)M_PI / 180.0f;
    sys[1].fetchKm = 320.0f; sys[1].spreadBlend = 1.0f; sys[1].swell = 0.9f;
    sys[1].peakEnhancement = 3.3f; sys[1].shortWavesFade = 0.1f;

    for (int i = 0; i < 2; ++i)
    {
        const float fetchM = std::max(1.0f, sys[i].fetchKm) * 1000.0f;
        const float U = std::max(0.1f, sys[i].windSpeed);
        sys[i].alpha = 0.076f * std::pow(FFT_G * fetchM / (U * U), -0.22f);
        sys[i].peakOmega = 22.0f * std::pow(U * fetchM / (FFT_G * FFT_G), -0.33f);
    }

    std::mt19937 rng(1337u);
    std::normal_distribution<float> gauss(0.0f, 1.0f);

    // OceanFFT: each cascade only carries the wavenumbers between six texels of its own tile and
    // six texels of the next one down. Without this band split the spectral peak is counted once
    // per cascade, so the 33 m tile is handed the same energy as the 733 m one.
    const int C = (int)ocean.cascades.size();
    for (int c = 0; c < C; ++c)
    {
        FftCascade& cas = ocean.cascades[c];
        const int N = FFT_N;
        const float dk = 2.0f * (float)M_PI / cas.size;
        const float kLow = (c == 0) ? 0.0001f : (2.0f * (float)M_PI / cas.size) * 6.0f;
        const float kHigh = (c == C - 1) ? 9999.0f
                                         : (2.0f * (float)M_PI / ocean.cascades[c + 1].size) * 6.0f;
        for (int ny = 0; ny < N; ++ny)
        {
            for (int nx = 0; nx < N; ++nx)
            {
                const float kx = dk * (float)(nx - N / 2);
                const float ky = dk * (float)(ny - N / 2);
                const float kLen = std::sqrt(kx * kx + ky * ky);
                if (kLen < 1e-4f) { cas.h0[(size_t)ny * N + nx] = FftCpx(); continue; }
                if (kLen < kLow || kLen > kHigh)
                {
                    cas.h0[(size_t)ny * N + nx] = FftCpx();
                    continue;
                }

                const float omega = fftDispersion(kLen);
                const float dOmega = fftDispersionDerivative(kLen);
                const float theta = std::atan2(ky, kx);

                float S = 0.0f;
                for (int s = 0; s < 2; ++s)
                {
                    const float fade = std::exp(-sys[s].shortWavesFade * sys[s].shortWavesFade
                                                * kLen * kLen);
                    S += jonswapOmega(sys[s], omega)
                       * directionSpectrum(sys[s], theta, omega) * fade;
                }
                S = std::max(S, 0.0f);

                // OceanFFT: E|h0|^2 = S(k) dk^2 / 2, with S(k) = S(omega) * |d omega / d k| / k.
                const float amp = std::sqrt(S * std::fabs(dOmega) / kLen * dk * dk) * 0.5f;
                cas.h0[(size_t)ny * N + nx] = FftCpx(gauss(rng) * amp, gauss(rng) * amp);
            }
        }
    }

    // The significant-height calibration measured at startup holds for any sea state: it corrects
    // the IFFT convention, not the spectrum shape.
    if (ocean.gain > 0.0f && std::fabs(ocean.gain - 1.0f) > 1e-6f)
    {
        for (size_t c = 0; c < ocean.cascades.size(); ++c)
            for (size_t i = 0; i < ocean.cascades[c].h0.size(); ++i)
            {
                ocean.cascades[c].h0[i].r *= ocean.gain;
                ocean.cascades[c].h0[i].i *= ocean.gain;
            }
    }
}

static void initFftOcean(FftOcean& ocean, float hs)
{
    // Cascade sizes taken from the reference: roughly x4.7 ratio each step, and deliberately not
    // integer multiples so the three tile patterns do not line up into a visible lattice.
    static const float sizes[FFT_CASCADES] = { 733.0f, 157.0f, 33.3f, 7.1f };
    static const float weights[FFT_CASCADES] = { 1.00f, 0.55f, 0.30f, 0.25f };

    ocean.cascades.resize(FFT_CASCADES);
    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        FftCascade& cas = ocean.cascades[c];
        cas.size = sizes[c];
        cas.weight = weights[c];
        const int N = FFT_N;
        cas.h0.assign((size_t)N * N, FftCpx());
        cas.ht.assign((size_t)N * N, FftCpx());
        cas.work.assign((size_t)N * N, FftCpx());
        cas.dx.assign((size_t)N * N, 0.0f);
        cas.dy.assign((size_t)N * N, 0.0f);
        cas.dz.assign((size_t)N * N, 0.0f);
        cas.foam.assign((size_t)N * N, 0.0f);
    }
    buildSpectrum(ocean, g_waveParams);

    // GPU side: one 128x128 slice per cascade. Texture2DArray wants a 2D Image per layer.
    const int N = FFT_N;
    ocean.texture = new MipmappedArrayTexture;
    ocean.texture->setTextureSize(N, N, FFT_CASCADES);
    ocean.texture->setInternalFormat(GL_RGBA16F_ARB);
    ocean.layers.clear();
    ocean.derivTexture = new MipmappedArrayTexture;
    ocean.derivTexture->setTextureSize(N, N, FFT_CASCADES);
    ocean.derivTexture->setInternalFormat(GL_RGBA16F_ARB);
    ocean.derivLayers.clear();
    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(N, N, 1, GL_RGBA, GL_FLOAT);
        img->setInternalTextureFormat(GL_RGBA16F_ARB);
        std::memset(img->data(), 0, (size_t)N * N * 4 * sizeof(float));
        ocean.layers.push_back(img);
        ocean.texture->setImage((unsigned)c, img.get());

        osg::ref_ptr<osg::Image> dimg = new osg::Image;
        dimg->allocateImage(N, N, 1, GL_RGBA, GL_FLOAT);
        dimg->setInternalTextureFormat(GL_RGBA16F_ARB);
        std::memset(dimg->data(), 0, (size_t)N * N * 4 * sizeof(float));
        ocean.derivLayers.push_back(dimg);
        ocean.derivTexture->setImage((unsigned)c, dimg.get());
    }
    // Mipmapped, like the reference: the fragment stage samples the derivatives with an implicit
    // LOD, and without a mip chain a distant sea aliases into sparkle instead of going smooth.
    ocean.texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    ocean.texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    ocean.texture->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    ocean.texture->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    ocean.texture->setDataVariance(osg::Object::DYNAMIC);
    ocean.derivTexture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR_MIPMAP_LINEAR);
    ocean.derivTexture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    ocean.derivTexture->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
    ocean.derivTexture->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
    ocean.derivTexture->setDataVariance(osg::Object::DYNAMIC);
    // 4x anisotropy: the sea is seen at grazing angles everywhere, which is the one case where an
    // isotropic mip chain blurs the far field into a flat sheet.
    ocean.derivTexture->setMaxAnisotropy(4.0f);

    // Amplitudes straight out of the JONSWAP constants are only as good as the alpha/fetch fit
    // (which assumes a fully developed sea), and the IFFT convention adds another unknown scale.
    // So: take the SHAPE from the spectrum, then calibrate the overall gain empirically against
    // the one number that matters -- significant wave height. Run one frame, measure the RMS
    // surface elevation, and scale h0 so that 4 sigma == Hs.
    ocean.significantHeight = hs;
    ocean.ready = true;
    updateFftOcean(ocean, 0.0f);

    double sumSq = 0.0;
    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        const FftCascade& cas = ocean.cascades[c];
        for (size_t i = 0; i < cas.dz.size(); ++i) sumSq += (double)cas.dz[i] * cas.dz[i];
    }
    // The whole surface's variance, not one cascade's: with the reference's band split each cascade
    // owns a different part of the spectrum, so normalising cascade 0 alone would push the entire
    // significant height into the long waves and leave the chop with nothing.
    const float measured = (float)std::sqrt(sumSq / (double)(FFT_N * FFT_N * FFT_CASCADES));
    const float sigmaTarget = hs * 0.25f;
    const float gain = (measured > 1e-7f) ? sigmaTarget / measured : 1.0f;

    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        FftCascade& cas = ocean.cascades[c];
        for (size_t i = 0; i < cas.h0.size(); ++i)
        {
            cas.h0[i].r *= gain;
            cas.h0[i].i *= gain;
        }
    }
    ocean.gain = gain;
    updateFftOcean(ocean, 0.0f);


    OSG_NOTICE << "[Tidewater] FFT ocean: " << FFT_CASCADES << " cascades of " << N << "^2, "
               << "tiles " << sizes[0] << "/" << sizes[1] << "/" << sizes[2]
               << " m, Hs = " << hs << " m, gain = " << gain
               << " (raw rms " << measured << " m)" << std::endl;
}

// The spectrum is assembled on a CENTRED wavenumber grid (kx = dk * (nx - N/2)), but fft2DInverse
// is a textbook radix-2 whose index 0 must be k = 0. The two differ by a half-period shift in each
// axis, which in the spatial domain is exactly a (-1)^(x+y) checkerboard. Leaving it in is not a
// subtle phase error: every texel flips sign against its neighbour, so the "waves" are white noise
// on the scale of one texel. The surface then has enormous per-texel slopes (the debug slope view
// shows a lattice), the Jacobian of the horizontal map is noise, and the foam threshold -- a
// threshold on that Jacobian -- saturates over the entire sea. That is what the flat grey-white
// sheet was. Flip the odd texels back: exact, and one multiply per sample.
static inline void fftUnshift(float* a, int n)
{
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
    for (int y = 0; y < n; ++y)
        for (int x = (y & 1); x < n; x += 2) a[(size_t)y * n + x] = -a[(size_t)y * n + x];
}

static void updateFftOcean(FftOcean& ocean, float t)
{
    if (!ocean.ready) return;
    const double fftT0 = osg::Timer::instance()->time_m();

    const int N = FFT_N;
    const float invN2 = 1.0f / (float)(N * N);

    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        FftCascade& cas = ocean.cascades[c];
        const float dk = 2.0f * (float)M_PI / cas.size;

        // --- evolve the spectrum: h(k,t) = h0(k) e^{iwt} + conj(h0(-k)) e^{-iwt} ------------
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int ny = 0; ny < N; ++ny)
        {
            for (int nx = 0; nx < N; ++nx)
            {
                const float kx = dk * (float)(nx - N / 2);
                const float ky = dk * (float)(ny - N / 2);
                const float kLen = std::sqrt(kx * kx + ky * ky);
                const size_t idx = (size_t)ny * N + nx;
                if (kLen < 1e-4f) { cas.ht[idx] = FftCpx(); continue; }

                const float omega = fftDispersion(kLen);
                const float ct = std::cos(omega * t), st = std::sin(omega * t);

                const FftCpx a0 = cas.h0[idx];
                const int mnx = (N - nx) & (N - 1);
                const int mny = (N - ny) & (N - 1);
                const FftCpx b0 = cas.h0[(size_t)mny * N + mnx];

                // a0 * e^{iwt}
                const FftCpx a(a0.r * ct - a0.i * st, a0.r * st + a0.i * ct);
                // conj(b0) * e^{-iwt}
                const FftCpx bc(b0.r, -b0.i);
                const FftCpx b(bc.r * ct + bc.i * st, -bc.r * st + bc.i * ct);
                cas.ht[idx] = FftCpx(a.r + b.r, a.i + b.i);
            }
        }

        // --- height field -----------------------------------------------------------------
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int i = 0; i < N * N; ++i) cas.work[i] = cas.ht[i];
        fft2DInverse(cas.work.data(), N);
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int i = 0; i < N * N; ++i) cas.dz[i] = cas.work[i].r * invN2;
        fftUnshift(cas.dz.data(), N);

        // --- horizontal displacement: IFFT( -i kx/|k| h ) and -i ky/|k| --------------------
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int ny = 0; ny < N; ++ny)
        {
            for (int nx = 0; nx < N; ++nx)
            {
                const float kx = dk * (float)(nx - N / 2);
                const float ky = dk * (float)(ny - N / 2);
                const float kLen = std::sqrt(kx * kx + ky * ky);
                const size_t idx = (size_t)ny * N + nx;
                if (kLen < 1e-4f) { cas.work[idx] = FftCpx(); continue; }
                const FftCpx h = cas.ht[idx];
                // (-i * m)(r + i i) = m*i - i*m*r
                const float mx = kx / kLen;
                cas.work[idx] = FftCpx(mx * h.i, -mx * h.r);
            }
        }
        fft2DInverse(cas.work.data(), N);
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int i = 0; i < N * N; ++i) cas.dx[i] = cas.work[i].r * invN2;
        fftUnshift(cas.dx.data(), N);

#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int ny = 0; ny < N; ++ny)
        {
            for (int nx = 0; nx < N; ++nx)
            {
                const float kx = dk * (float)(nx - N / 2);
                const float ky = dk * (float)(ny - N / 2);
                const float kLen = std::sqrt(kx * kx + ky * ky);
                const size_t idx = (size_t)ny * N + nx;
                if (kLen < 1e-4f) { cas.work[idx] = FftCpx(); continue; }
                const FftCpx h = cas.ht[idx];
                const float my = ky / kLen;
                cas.work[idx] = FftCpx(my * h.i, -my * h.r);
            }
        }
        fft2DInverse(cas.work.data(), N);
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int i = 0; i < N * N; ++i) cas.dy[i] = cas.work[i].r * invN2;
        fftUnshift(cas.dy.data(), N);

        // Tessendorf lambda. Done here so the derivative texture and the Jacobian below describe
        // the surface that is actually drawn (the vertex shader used to apply it instead, which
        // left the foam model looking at an unscaled surface).
        const float lam = ocean.choppiness;
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int i = 0; i < N * N; ++i) { cas.dx[i] *= lam; cas.dy[i] *= lam; }
    }

    // --- pack into the texture arrays -----------------------------------------------------
    // dt is measured in SIMULATED seconds: the foam has to linger for as long as the waves that
    // made it take to move on, and the whole ocean runs on the panel's animation speed.
    const float dt = (float)std::max(0.0, t - ocean.lastTime);
    ocean.lastTime = t;
    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        FftCascade& cas = ocean.cascades[c];
        float* dst = (float*)ocean.layers[c]->data();
        float* ddst = (float*)ocean.derivLayers[c]->data();
        const float inv2t = 1.0f / (2.0f * (cas.size / (float)N));
#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
        for (int y = 0; y < N; ++y)
        {
            const int yd = (y - 1) & (N - 1), yu = (y + 1) & (N - 1);
            for (int x = 0; x < N; ++x)
            {
                const int xl = (x - 1) & (N - 1), xr = (x + 1) & (N - 1);
                const size_t idx = (size_t)y * N + x;
                float* px = dst + idx * 4;
                px[0] = cas.dx[idx];
                px[1] = cas.dy[idx];
                px[2] = cas.dz[idx];

                // Slopes of the height field and the diagonal terms of the horizontal displacement
                // gradient. The fragment stage divides the slopes by (1 + diagonal), which is the
                // choppy-surface correction: the crest is compressed, so its true slope is steeper
                // than the height field alone says.
                const float szx = (cas.dz[(size_t)y * N + xr] - cas.dz[(size_t)y * N + xl]) * inv2t;
                const float szy = (cas.dz[(size_t)yu * N + x] - cas.dz[(size_t)yd * N + x]) * inv2t;
                const float dxx = (cas.dx[(size_t)y * N + xr] - cas.dx[(size_t)y * N + xl]) * inv2t;
                const float dyy = (cas.dy[(size_t)yu * N + x] - cas.dy[(size_t)yd * N + x]) * inv2t;
                const float dxy = (cas.dx[(size_t)yu * N + x] - cas.dx[(size_t)yd * N + x]) * inv2t;

                // Jacobian of the horizontal map: below 1 the surface is compressed (a crest), and
                // below the bias it is folding, which is where a whitecap is born.
                const float J = (1.0f + dxx) * (1.0f + dyy) - dxy * dxy;
                const float gen = std::min(1.0f, std::max(0.0f, (ocean.foamBias - J) * ocean.foamGain));
                const float prev = cas.foam[idx];
                const float f = prev * std::exp(-ocean.foamDecay * dt) + gen * ocean.foamAdd * dt;
                const float fNew = std::min(1.5f, std::max(0.0f, std::max(f, gen * 0.5f)));
                cas.foam[idx] = fNew;
                px[3] = fNew;

                float* pd = ddst + idx * 4;
                pd[0] = szx;
                pd[1] = szy;
                pd[2] = dxx;
                pd[3] = dyy;
            }
        }
    }

    for (int c = 0; c < FFT_CASCADES; ++c)
    {
        ocean.layers[c]->dirty();
        ocean.derivLayers[c]->dirty();
    }

    // TW_DEBUG_OCEAN=1 prints the actual range of the foam channel. The foam threshold in the
    // shader is meaningless without it: the value is a strain, not a height, so its scale depends
    // entirely on the texel spacing of each cascade.
    static int debugFrames = 0;
    const char* dbg = std::getenv("TW_DEBUG_OCEAN");
    if (dbg && dbg[0] == '1' && debugFrames < 3)
    {
        for (int c = 0; c < FFT_CASCADES; ++c)
        {
            const float* d = (const float*)ocean.layers[c]->data();
            const float* dd = (const float*)ocean.derivLayers[c]->data();
            float mn = 1e9f, mx = 0.0f, sum = 0.0f;
            double sDz = 0.0, sSlope = 0.0, sDxx = 0.0, sJac = 0.0, sFoam = 0.0;
            for (int i = 0; i < N * N; ++i)
            {
                float v = d[i * 4 + 3];
                mn = std::min(mn, v); mx = std::max(mx, v); sum += v;
                sDz += (double)d[i * 4 + 2] * d[i * 4 + 2];
                sSlope += (double)dd[i * 4 + 0] * dd[i * 4 + 0]
                        + (double)dd[i * 4 + 1] * dd[i * 4 + 1];
                sDxx += (double)dd[i * 4 + 2] * dd[i * 4 + 2]
                      + (double)dd[i * 4 + 3] * dd[i * 4 + 3];
                const double j = (1.0 + dd[i * 4 + 2]) * (1.0 + dd[i * 4 + 3]);
                sJac += j;
                sFoam += v;
            }
            const double inv = 1.0 / (double)(N * N);
            OSG_NOTICE << "[Tidewater] cascade " << c << " size " << ocean.cascades[c].size
                       << " m: rmsDz " << std::sqrt(sDz * inv)
                       << " rmsSlope " << std::sqrt(sSlope * inv)
                       << " rmsDiag " << std::sqrt(sDxx * inv)
                       << " meanJ " << (sJac * inv)
                       << " | foam min " << mn << " max " << mx << " mean " << sum / (float)(N * N)
                       << std::endl;
        }
        debugFrames++;
    }

    // TW_FFTLOG=1: wall time of the CPU FFT + packing + upload per frame (the 256^2 grid is ~4.6x
    // the work of the old 128^2 one; this is the number that says whether it is affordable).
    const double fftMs = osg::Timer::instance()->time_m() - fftT0;
    if (std::getenv("TW_FFTLOG"))
    {
        static double sumMs = 0.0; static int frames = 0;
        sumMs += fftMs; ++frames;
        if (frames == 60)
        {
            OSG_NOTICE << "[Tidewater] FFT update: " << (sumMs / frames) << " ms/frame over "
                       << frames << " frames (" << FFT_CASCADES << " cascades of " << FFT_N
                       << "^2, 3 IFFTs each)" << std::endl;
            sumMs = 0.0; frames = 0;
        }
    }
}

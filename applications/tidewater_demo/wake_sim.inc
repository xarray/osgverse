// ============================================================================ WakeSim: Kelvin wave field (M2 N9)
//
// WakeSim.js's free surface is a spectral simulation (512^2, 0.4 m cells, exact dispersion
// |k| tanh(|k| d)) that feeds the ocean with (dh/dx, dh/dz, foam, aeration): the slopes go into the
// water normal (WaterSurface.js:309-312), the foam into the coverage sum and the aeration into the
// milky in-scatter. The port already carried the *foam / aeration / turbulence* half of that field
// (boat.inc wakeUpdate: transom wash, propeller race, bow band, the V-shaped white water, the same
// hull-immersion map and generation/decay/break-up), left behind in the water in world coordinates.
// What it lacked was the free-surface half: the wake was a flat decal with no normal response, so
// it read as a painted patch on the sea instead of as water.
//
// This file adds the missing slopes as a steady deep-water Kelvin approximation, evaluated on the
// CPU in the boat frame and packed into the same wake texture (B/A = dh/dx, dh/dz, see
// boat.inc wakeTexture):
//   * transverse waves behind the hull: phase k_T * aft, k_T = g / U^2 (wavelength clamped to
//     7..24 m so the pattern stays readable inside the 256 m window at the demo speeds);
//   * divergent waves on the two cusp arms at the Kelvin angle (19.47 deg): wave vector at 35.26
//     deg to the track, k_D = g / (U^2 cos^2 35.26) = 1.5 k_T, so the cusp wavelength is 2/3 of the
//     transverse one and the crests cross the arm as the classic feathered V;
//   * a short near-field chop right behind the transom (3.6 m), which is where the reference's
//     near-field hull template (WakeSim TW/TH) puts most of its amplitude.
// Each component is a phase gradient: slope = -A sin(phi) * grad(phi). With phi = k * (aft) and
// aft = zAft - (p - boatPos).fwd, a fixed world point sees omega = k U, which is the deep-water
// dispersion relation for the transverse waves (k = g/U^2) -- the pattern translates with the boat
// as a steady Kelvin wake does. The foam stays behind in the world (it is advected only by decay),
// exactly the split the reference gets from simulating h in world space and leaving the foam there.
// Turning the boat swings the V with the hull while the old foam remains in the water.
//
// Not reproduced from WakeSim.js (documented in tmp/m2/boat.md): exact dispersion / shoaling over
// the reef and beach (the reference runs four depth operators), wave breaking that feeds the foam
// (the port lays the foam arms down analytically in wakeUpdate), pier piles as scatterers, and the
// spectral propagation of crossing wakes. The slopes here are attached to the boat, not propagated
// through the water.

#ifndef TW_WAKE_SIM_INC
#define TW_WAKE_SIM_INC

// Included from inside namespace twBoat in boat.inc (after the noise + hull-map helpers and g_b).
    struct WakePose
    {
        float px, pz;      // boat position (reference x, z)
        float cs, sn;      // cos/sin heading
        float U;           // horizontal speed (m/s)
        float speedK;      // amplitude ramp: 0 when stopped .. ~1.15 at cruise
        float zAft;        // transom z in the boat frame
    };

    static void wakePoseInit(WakePose& P)
    {
        P.px = g_b.position.x();
        P.pz = g_b.position.z();
        P.cs = std::cos(g_b.heading);
        P.sn = std::sin(g_b.heading);
        P.U = std::sqrt(g_b.velocity.x() * g_b.velocity.x()
                      + g_b.velocity.z() * g_b.velocity.z());
        P.speedK = (P.U < 1.0f) ? 0.0f
                 : sstep(P.U, 1.2f, 5.5f) * clampf(P.U / 7.5f, 0.55f, 1.15f);
        P.zAft = g_b.zAft;
    }

    // World-space surface slope (dh/dx, dh/dz) of the Kelvin wake at a world point, from the
    // current boat pose. Returns 0 outside the wake wedge / under the hull / when not making way.
    static void wakeKelvinSlopes(const WakePose& P, float wx, float wz, float& sx, float& sz)
    {
        sx = 0.0f; sz = 0.0f;
        if (P.speedK <= 0.0f) return;

        const float rx = wx - P.px, rz = wz - P.pz;
        const float bx = rx * P.cs - rz * P.sn;      // lateral (+ port)
        const float bz = rx * P.sn + rz * P.cs;      // forward
        const float aft = P.zAft - bz;               // distance behind the transom (m)
        if (aft < -0.4f || aft > 78.0f) return;
        const float lat = std::fabs(bx);
        const float wedge = 0.3541f * aft + 1.4f;    // Kelvin half-angle tan = 0.3541
        if (lat > wedge + 3.5f) return;

        // no wake waves under the hull: the hull map is the design immersion there
        const float under = sstep(g_b.hull.at(lat, bz), 0.008f, 0.05f);
        if (under > 0.995f) return;
        const float outside = 1.0f - under;

        const float side = (bx >= 0.0f) ? 1.0f : -1.0f;
        const float latS = side * bx;
        const float fwdX = P.sn, fwdZ = P.cs;        // boat forward (ref x, z)
        const float portX = P.cs, portZ = -P.sn;     // boat port (ref x, z)
        float gx = 0.0f, gz = 0.0f;                  // accumulated world slope

        // ---- 1) near-field chop right behind the transom (short waves, fade over ~7 m)
        {
            const float k = 2.0f * PI_F / 3.6f;
            const float wN = 1.35f + 0.11f * std::max(aft, 0.0f);
            const float env = sstep(aft, -0.4f, 1.0f) * std::exp(-std::max(aft, 0.0f) / 6.5f)
                            * std::exp(-(lat * lat) / (wN * wN));
            const float a = 0.20f * P.speedK * env * std::sin(k * aft);
            gx += a * fwdX; gz += a * fwdZ;
        }

        // ---- 2) transverse waves: crests perpendicular to the track, long and slow decay
        const float lamT = clampf(2.0f * PI_F * P.U * P.U / GRAV, 7.0f, 24.0f);
        const float kT = 2.0f * PI_F / lamT;
        {
            const float wT = 0.62f * wedge + 1.0f;
            const float env = sstep(aft, 2.0f, 8.0f) * std::exp(-aft / 26.0f)
                            * std::exp(-(lat * lat) / (wT * wT));
            const float a = 0.16f * P.speedK * env * std::sin(kT * aft);
            gx += a * fwdX; gz += a * fwdZ;
        }

        // ---- 3) divergent waves on the cusp arms (19.47 deg), wave vector at 35.26 deg
        {
            const float cosD = 0.8165f, sinD = 0.5774f;      // wave vector direction
            const float kD = 1.5f * kT;                      // g / (U^2 cos^2 35.26)
            const float armW = 0.85f + 0.075f * aft;
            const float dArm = (latS - 0.3541f * aft) / armW;
            const float env = std::exp(-dArm * dArm) * sstep(aft, 1.5f, 5.0f)
                            * std::exp(-aft / 40.0f);
            const float ph = kD * (aft * cosD + latS * sinD);
            const float a = 0.30f * P.speedK * env * std::sin(ph);
            // gradient of the phase in world xz, with the slope sign of dh/dx: grad(phi) is
            // kD * (cosD * (-fwd) + side * sinD * port); slope = -A sin(phi) * grad(phi)
            gx += a * (cosD * fwdX - side * sinD * portX);
            gz += a * (cosD * fwdZ - side * sinD * portZ);
        }

        sx = gx * outside;
        sz = gz * outside;
    }

#endif

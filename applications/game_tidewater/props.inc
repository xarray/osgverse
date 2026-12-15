// Pier, boardwalk, the fish stand and the stilt hut that frame the title frame.
//
// The reference's title frame is not a landscape: it is a pier. The eye stands on the boardwalk at
// the foot of the pier, the deck runs to a T-head over the water, and two buildings frame it -- the
// pale-blue stilt hut S1 on the left, Joe's fish stand on the right. Every number below comes from
// the reference sources rather than from the picture:
//   pier      WORLD.pier  { x 55, zStart -64, zEnd 40, deck 2.3, width 2.6, head 14 x 7 }
//                          src/world/WorldLayout.js:12
//   boardwalk the spline Village.js:98 builds: foot of the pier steps -> (54.6,-72) -> (52.4,-82)
//             -> (48.4,-92) -> (44.8,-100.5) -> (42.6,-107.2), width 1.8, lift 0.26
//   hut S1    spec 'S1' in Village.js _layout(): x 67.8, z -64.6, yaw 0.05, 4.0 x 4.2, floor 3.0,
//             stilts, gableFront rust metal roof, pale blue siding, white trim, red shutters
//   fish stand FishStand.js STAND { x 49.9, z -74.6, yaw 1.45 }, stall 2.6 wide x 1.6 deep, counter
//             at +z, weathered planks, corrugated tin roof, hand-painted sign, hangs floats
// The local frame is z-up with local y = reference z and local x = reference -x (twWorldX).

#ifndef TW_PROPS_INC
#define TW_PROPS_INC

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct PropBuilder
{
    MeshBuilder mesh;

    void quad(const osg::Vec3& a, const osg::Vec3& b, const osg::Vec3& c, const osg::Vec3& d,
              const osg::Vec3& n, const osg::Vec4& col,
              float ua, float va, float ub, float vb, float mat)
    {
        int i0 = mesh.addVertex(a, n, col, osg::Vec3(ua, va, mat));
        int i1 = mesh.addVertex(b, n, col, osg::Vec3(ub, va, mat));
        int i2 = mesh.addVertex(c, n, col, osg::Vec3(ub, vb, mat));
        int i3 = mesh.addVertex(d, n, col, osg::Vec3(ua, vb, mat));
        mesh.addQuad(i0, i1, i2, i3);
    }

    // Axis-aligned box. `uAlong` picks which world axis the grain runs along (0=x,1=y,2=z); the
    // material id goes into uv.z for the shader.
    void box(const osg::Vec3& c, const osg::Vec3& h, const osg::Vec4& col, float mat,
             int uAlong = 0)
    {
        const float x0 = c.x() - h.x(), x1 = c.x() + h.x();
        const float y0 = c.y() - h.y(), y1 = c.y() + h.y();
        const float z0 = c.z() - h.z(), z1 = c.z() + h.z();

        const float ux = h.x() * 2.0f, uy = h.y() * 2.0f, uz = h.z() * 2.0f;
        if (uAlong == 0)
        {
            quad(osg::Vec3(x0, y0, z1), osg::Vec3(x1, y0, z1), osg::Vec3(x1, y1, z1), osg::Vec3(x0, y1, z1),
                 osg::Vec3(0, 0, 1), col, 0, 0, ux, uy, mat);
            quad(osg::Vec3(x0, y1, z0), osg::Vec3(x1, y1, z0), osg::Vec3(x1, y0, z0), osg::Vec3(x0, y0, z0),
                 osg::Vec3(0, 0, -1), col, 0, 0, ux, uy, mat);
            quad(osg::Vec3(x0, y0, z0), osg::Vec3(x1, y0, z0), osg::Vec3(x1, y0, z1), osg::Vec3(x0, y0, z1),
                 osg::Vec3(0, -1, 0), col, 0, 0, ux, uz, mat);
            quad(osg::Vec3(x1, y1, z0), osg::Vec3(x0, y1, z0), osg::Vec3(x0, y1, z1), osg::Vec3(x1, y1, z1),
                 osg::Vec3(0, 1, 0), col, 0, 0, ux, uz, mat);
            quad(osg::Vec3(x0, y1, z0), osg::Vec3(x0, y0, z0), osg::Vec3(x0, y0, z1), osg::Vec3(x0, y1, z1),
                 osg::Vec3(-1, 0, 0), col, 0, 0, uy, uz, mat);
            quad(osg::Vec3(x1, y0, z0), osg::Vec3(x1, y1, z0), osg::Vec3(x1, y1, z1), osg::Vec3(x1, y0, z1),
                 osg::Vec3(1, 0, 0), col, 0, 0, uy, uz, mat);
        }
        else
        {
            quad(osg::Vec3(x0, y0, z1), osg::Vec3(x0, y1, z1), osg::Vec3(x1, y1, z1), osg::Vec3(x1, y0, z1),
                 osg::Vec3(0, 0, 1), col, 0, 0, uy, ux, mat);
            quad(osg::Vec3(x0, y1, z0), osg::Vec3(x0, y0, z0), osg::Vec3(x1, y0, z0), osg::Vec3(x1, y1, z0),
                 osg::Vec3(0, 0, -1), col, 0, 0, uy, ux, mat);
            quad(osg::Vec3(x0, y0, z0), osg::Vec3(x0, y1, z0), osg::Vec3(x0, y1, z1), osg::Vec3(x0, y0, z1),
                 osg::Vec3(-1, 0, 0), col, 0, 0, uy, uz, mat);
            quad(osg::Vec3(x1, y0, z0), osg::Vec3(x1, y1, z0), osg::Vec3(x1, y1, z1), osg::Vec3(x1, y0, z1),
                 osg::Vec3(1, 0, 0), col, 0, 0, uy, uz, mat);
            quad(osg::Vec3(x0, y0, z0), osg::Vec3(x1, y0, z0), osg::Vec3(x1, y0, z1), osg::Vec3(x0, y0, z1),
                 osg::Vec3(0, -1, 0), col, 0, 0, ux, uz, mat);
            quad(osg::Vec3(x1, y1, z0), osg::Vec3(x0, y1, z0), osg::Vec3(x0, y1, z1), osg::Vec3(x1, y1, z1),
                 osg::Vec3(0, 1, 0), col, 0, 0, ux, uz, mat);
        }
    }

    // ---------------------------------------------------------------- beams, rings, lathes
    //
    // The reference builds its props out of six primitives (village/GeoBuilder.js: box, cyl,
    // lathe, torus, tube, rod, slab, beam). The four below are the ones Props.js, Pier.js and
    // StallKit.js actually reach for, ported so the local objects can be the same shapes instead
    // of stacked boxes.

    // Oriented box from a to b: rails, braces, rods, chains, oars.
    void beam(const osg::Vec3& a, const osg::Vec3& b, float halfW, float halfH,
              const osg::Vec4& col, float mat)
    {
        osg::Vec3 u = b - a;
        const float len = u.length();
        if (len < 1e-5f) return;
        u /= len;
        const osg::Vec3 ref = (std::fabs(u.z()) < 0.9f) ? osg::Vec3(0, 0, 1) : osg::Vec3(1, 0, 0);
        osg::Vec3 s = u ^ ref; s.normalize();
        osg::Vec3 t = s ^ u; t.normalize();
        const osg::Vec3 as = s * halfW, at = t * halfH;
        const osg::Vec3 c00 = a - as - at, c10 = a + as - at, c11 = a + as + at, c01 = a - as + at;
        const osg::Vec3 d00 = b - as - at, d10 = b + as - at, d11 = b + as + at, d01 = b - as + at;
        // side faces (normals +-s, +-t) and the two ends
        quad(c00, d00, d10, c10, -t, col, 0, 0, len, halfW * 2.0f, mat);
        quad(c11, d11, d01, c01, t, col, 0, 0, len, halfW * 2.0f, mat);
        quad(c10, d10, d11, c11, s, col, 0, 0, len, halfH * 2.0f, mat);
        quad(c01, d01, d00, c00, -s, col, 0, 0, len, halfH * 2.0f, mat);
        quad(c01, c00, c10, c11, -u, col, 0, 0, halfW * 2.0f, halfH * 2.0f, mat);
        quad(d00, d01, d11, d10, u, col, 0, 0, halfW * 2.0f, halfH * 2.0f, mat);
    }

    // Box rotated about the vertical axis (a stack of crates at an angle, a tilted board).
    void boxYaw(const osg::Vec3& c, const osg::Vec3& h, float yaw, const osg::Vec4& col, float mat)
    {
        const osg::Vec3 ex(std::cos(yaw), std::sin(yaw), 0), ey(-std::sin(yaw), std::cos(yaw), 0),
                      ez(0, 0, 1);
        const osg::Vec3 X = ex * h.x(), Y = ey * h.y(), Z = ez * h.z();
        const osg::Vec3 p000 = c - X - Y - Z, p100 = c + X - Y - Z, p110 = c + X + Y - Z,
                      p010 = c - X + Y - Z;
        const osg::Vec3 p001 = c - X - Y + Z, p101 = c + X - Y + Z, p111 = c + X + Y + Z,
                      p011 = c - X + Y + Z;
        quad(p001, p101, p111, p011, ez, col, 0, 0, h.x() * 2, h.y() * 2, mat);
        quad(p010, p110, p100, p000, -ez, col, 0, 0, h.x() * 2, h.y() * 2, mat);
        quad(p000, p100, p101, p001, -ey, col, 0, 0, h.x() * 2, h.z() * 2, mat);
        quad(p111, p110, p010, p011, ey, col, 0, 0, h.x() * 2, h.z() * 2, mat);
        quad(p010, p000, p001, p011, -ex, col, 0, 0, h.y() * 2, h.z() * 2, mat);
        quad(p101, p100, p110, p111, ex, col, 0, 0, h.y() * 2, h.z() * 2, mat);
    }

    // Ring (torus) about `axis`: tyres, life rings, rope coils, lobster-pot hoops, chains.
    // `arc` < 2*pi leaves it open (half hoops on the traps, the bucket handle).
    void ring(const osg::Vec3& c, const osg::Vec3& axis, float R, float r, int radial, int tubular,
              const osg::Vec4& col, float mat, float arc = 6.2831853f, bool caps = false,
              float arcStart = 0.0f)
    {
        osg::Vec3 n = axis; n.normalize();
        const osg::Vec3 ref = (std::fabs(n.z()) < 0.9f) ? osg::Vec3(0, 0, 1) : osg::Vec3(1, 0, 0);
        osg::Vec3 e1 = n ^ ref; e1.normalize();
        osg::Vec3 e2 = n ^ e1; e2.normalize();
        for (int i = 0; i < tubular; ++i)
        {
            const float a0 = arcStart + arc * (float)i / tubular;
            const float a1 = arcStart + arc * (float)(i + 1) / tubular;
            const osg::Vec3 d0 = e1 * std::cos(a0) + e2 * std::sin(a0);
            const osg::Vec3 d1 = e1 * std::cos(a1) + e2 * std::sin(a1);
            for (int j = 0; j < radial; ++j)
            {
                const float b0 = 6.2831853f * (float)j / radial, b1 = 6.2831853f * (float)(j + 1) / radial;
                const osg::Vec3 n0 = d0 * std::cos(b0) + n * std::sin(b0);
                const osg::Vec3 n1 = d0 * std::cos(b1) + n * std::sin(b1);
                const osg::Vec3 n2 = d1 * std::cos(b1) + n * std::sin(b1);
                const osg::Vec3 n3 = d1 * std::cos(b0) + n * std::sin(b0);
                const osg::Vec3 p0 = c + d0 * R + n0 * r, p1 = c + d0 * R + n1 * r;
                const osg::Vec3 p2 = c + d1 * R + n2 * r, p3 = c + d1 * R + n3 * r;
                const int i0 = mesh.addVertex(p0, n0, col, osg::Vec3(a0 * R, b0 * r, mat));
                const int i1 = mesh.addVertex(p1, n1, col, osg::Vec3(a0 * R, b1 * r, mat));
                const int i2 = mesh.addVertex(p2, n2, col, osg::Vec3(a1 * R, b1 * r, mat));
                const int i3 = mesh.addVertex(p3, n3, col, osg::Vec3(a1 * R, b0 * r, mat));
                mesh.addQuad(i0, i1, i2, i3);
            }
        }
        if (!caps || arc > 6.283f) return;
        for (int e = 0; e < 2; ++e)
        {
            const float a = e ? arc : 0.0f;
            const osg::Vec3 d = e1 * std::cos(a) + e2 * std::sin(a);
            const int ci = mesh.addVertex(c + d * R, d, col, osg::Vec3(0, 0, mat));
            for (int j = 0; j < radial; ++j)
            {
                const float b0 = 6.2831853f * (float)j / radial;
                const float b1 = 6.2831853f * (float)(j + 1) / radial;
                const int i0 = mesh.addVertex(c + d * R + (d * std::cos(b0) + n * std::sin(b0)) * r,
                                              d, col, osg::Vec3(r, 0, mat));
                const int i1 = mesh.addVertex(c + d * R + (d * std::cos(b1) + n * std::sin(b1)) * r,
                                              d, col, osg::Vec3(0, r, mat));
                if (e) mesh.addTriangle(ci, i0, i1); else mesh.addTriangle(ci, i1, i0);
            }
        }
    }

    // Surface of revolution about the vertical axis through `base`. Profile is (radius, height)
    // in metres, bottom to top: bollards, buoys, buckets, barrels, lamp caps, the scale pan.
    void lathe(const osg::Vec3& base, const std::vector<osg::Vec2>& prof, int segs,
               const osg::Vec4& col, float mat, bool capTop = true, bool capBottom = true)
    {
        if (prof.size() < 2) return;
        for (size_t k = 0; k + 1 < prof.size(); ++k)
        {
            const float r0 = prof[k].x(), r1 = prof[k + 1].x();
            const float z0 = prof[k].y(), z1 = prof[k + 1].y();
            if (r0 < 1e-5f && r1 < 1e-5f) continue;
            float dr = r1 - r0, dz = z1 - z0;
            const float dl = std::sqrt(dr * dr + dz * dz);
            if (dl < 1e-6f) continue;
            // outward normal of the profile segment in the (r,z) plane
            const float nr = dz / dl, nz = -dr / dl;
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = 6.2831853f * (float)i / segs;
                const float a1 = 6.2831853f * (float)(i + 1) / segs;
                const osg::Vec3 d0(std::cos(a0), std::sin(a0), 0), d1(std::cos(a1), std::sin(a1), 0);
                const osg::Vec3 n0 = d0 * nr + osg::Vec3(0, 0, nz);
                const osg::Vec3 n1 = d1 * nr + osg::Vec3(0, 0, nz);
                const osg::Vec3 p0 = base + d0 * r0 + osg::Vec3(0, 0, z0);
                const osg::Vec3 p1 = base + d1 * r0 + osg::Vec3(0, 0, z0);
                const osg::Vec3 p2 = base + d1 * r1 + osg::Vec3(0, 0, z1);
                const osg::Vec3 p3 = base + d0 * r1 + osg::Vec3(0, 0, z1);
                quad(p0, p1, p2, p3, (n0 + n1) * 0.5f, col,
                     a0 * r0, z0, a1 * r0, z1, mat);
                if (r1 < 1e-5f || r0 < 1e-5f) { /* degenerate end: quad collapses, fine */ }
            }
        }
        const float rT = prof.back().x(), zT = prof.back().y();
        const float rB = prof.front().x(), zB = prof.front().y();
        if (capTop && rT > 1e-4f)
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = 6.2831853f * (float)i / segs;
                const float a1 = 6.2831853f * (float)(i + 1) / segs;
                const int c0 = mesh.addVertex(base + osg::Vec3(0, 0, zT), osg::Vec3(0, 0, 1), col,
                                              osg::Vec3(0, 0, mat));
                const int c1 = mesh.addVertex(base + osg::Vec3(std::cos(a0) * rT, std::sin(a0) * rT, zT),
                                              osg::Vec3(0, 0, 1), col, osg::Vec3(rT, 0, mat));
                const int c2 = mesh.addVertex(base + osg::Vec3(std::cos(a1) * rT, std::sin(a1) * rT, zT),
                                              osg::Vec3(0, 0, 1), col, osg::Vec3(0, rT, mat));
                mesh.addTriangle(c0, c2, c1);
            }
        if (capBottom && rB > 1e-4f && zB > -1e-4f)
            for (int i = 0; i < segs; ++i)
            {
                const float a0 = 6.2831853f * (float)i / segs;
                const float a1 = 6.2831853f * (float)(i + 1) / segs;
                const int c0 = mesh.addVertex(base + osg::Vec3(0, 0, zB), osg::Vec3(0, 0, -1), col,
                                              osg::Vec3(0, 0, mat));
                const int c1 = mesh.addVertex(base + osg::Vec3(std::cos(a0) * rB, std::sin(a0) * rB, zB),
                                              osg::Vec3(0, 0, -1), col, osg::Vec3(rB, 0, mat));
                const int c2 = mesh.addVertex(base + osg::Vec3(std::cos(a1) * rB, std::sin(a1) * rB, zB),
                                              osg::Vec3(0, 0, -1), col, osg::Vec3(0, rB, mat));
                mesh.addTriangle(c0, c1, c2);
            }
    }

    // Frustum about the vertical axis: piles, buckets, the lantern body.
    void cone(const osg::Vec3& base, float r0, float r1, float height, int sides,
              const osg::Vec4& col, float mat, bool capTop = true)
    {
        std::vector<osg::Vec2> p;
        p.push_back(osg::Vec2(r0, 0.0f));
        p.push_back(osg::Vec2(r1, height));
        lathe(base, p, sides, col, mat, capTop, false);
    }

    // Swept polyline (ropes, chains, net lines, cable). Segment-local frames: a bend leaves a
    // sub-millimetre notch at rope radii, which is invisible at the distances these appear at.
    void tube(const std::vector<osg::Vec3>& pts, float r, int sides,
              const osg::Vec4& col, float mat)
    {
        for (size_t k = 0; k + 1 < pts.size(); ++k)
        {
            const osg::Vec3 a = pts[k], b = pts[k + 1];
            osg::Vec3 u = b - a;
            const float len = u.length();
            if (len < 1e-6f) continue;
            u /= len;
            const osg::Vec3 ref = (std::fabs(u.z()) < 0.9f) ? osg::Vec3(0, 0, 1) : osg::Vec3(1, 0, 0);
            osg::Vec3 e1 = u ^ ref; e1.normalize();
            osg::Vec3 e2 = u ^ e1; e2.normalize();
            for (int i = 0; i < sides; ++i)
            {
                const float a0 = 6.2831853f * (float)i / sides;
                const float a1 = 6.2831853f * (float)(i + 1) / sides;
                const osg::Vec3 d0 = e1 * std::cos(a0) + e2 * std::sin(a0);
                const osg::Vec3 d1 = e1 * std::cos(a1) + e2 * std::sin(a1);
                quad(a + d0 * r, a + d1 * r, b + d1 * r, b + d0 * r, (d0 + d1) * 0.5f, col,
                     0, 0, 0.0f, len, mat);
            }
        }
    }

    // Lat-long sphere: hanging floats, ball fenders.
    void sphereAt(const osg::Vec3& c, float r, int ws, int hs, const osg::Vec4& col, float mat)
    {
        for (int j = 0; j < hs; ++j)
        {
            const float p0 = 3.14159265f * (float)j / hs - 1.5707963f;
            const float p1 = 3.14159265f * (float)(j + 1) / hs - 1.5707963f;
            for (int i = 0; i < ws; ++i)
            {
                const float a0 = 6.2831853f * (float)i / ws;
                const float a1 = 6.2831853f * (float)(i + 1) / ws;
                const osg::Vec3 n00(std::cos(p0) * std::cos(a0), std::cos(p0) * std::sin(a0), std::sin(p0));
                const osg::Vec3 n01(std::cos(p0) * std::cos(a1), std::cos(p0) * std::sin(a1), std::sin(p0));
                const osg::Vec3 n11(std::cos(p1) * std::cos(a1), std::cos(p1) * std::sin(a1), std::sin(p1));
                const osg::Vec3 n10(std::cos(p1) * std::cos(a0), std::cos(p1) * std::sin(a0), std::sin(p1));
                quad(c + n00 * r, c + n01 * r, c + n11 * r, c + n10 * r, n00, col,
                     0, 0, r * 2, r * 2, mat);
            }
        }
    }

    // A flat quad extruded by `thick`: roof sheets, sign boards, the chalkboard panels.
    void quadSlab(const osg::Vec3& p0, const osg::Vec3& p1, const osg::Vec3& p2,
                  const osg::Vec3& p3, float thick, const osg::Vec4& col, float mat,
                  float uLen = 1.0f, float vLen = 1.0f)
    {
        osg::Vec3 n = (p1 - p0) ^ (p3 - p0);
        if (n.length() < 1e-9f) return;
        n.normalize();
        const osg::Vec3 o = n * (thick * 0.5f);
        const osg::Vec3 a0 = p0 + o, a1 = p1 + o, a2 = p2 + o, a3 = p3 + o;
        const osg::Vec3 b0 = p0 - o, b1 = p1 - o, b2 = p2 - o, b3 = p3 - o;
        quad(a0, a1, a2, a3, n, col, 0, 0, uLen, vLen, mat);
        quad(b3, b2, b1, b0, -n, col, 0, 0, uLen, vLen, mat);
        quad(b0, b1, a1, a0, ((p1 - p0) ^ n), col, 0, 0, uLen, thick, mat);
        quad(b1, b2, a2, a1, ((p2 - p1) ^ n), col, 0, 0, uLen, thick, mat);
        quad(b2, b3, a3, a2, ((p3 - p2) ^ n), col, 0, 0, uLen, thick, mat);
        quad(b3, b0, a0, a3, ((p0 - p3) ^ n), col, 0, 0, uLen, thick, mat);
    }

    // A simple prism: enough for piles, posts and the round buoys.
    void cylinder(const osg::Vec3& base, float radius, float height, int sides,
                  const osg::Vec4& col, float mat)
    {
        const osg::Vec3 up(0, 0, 1);
        for (int i = 0; i < sides; ++i)
        {
            float a0 = 2.0f * (float)M_PI * i / sides;
            float a1 = 2.0f * (float)M_PI * (i + 1) / sides;
            osg::Vec3 d0(std::cos(a0), std::sin(a0), 0), d1(std::cos(a1), std::sin(a1), 0);
            osg::Vec3 p0 = base + d0 * radius, p1 = base + d1 * radius;
            osg::Vec3 n = (d0 + d1); n.normalize();
            quad(p0, p1, p1 + up * height, p0 + up * height, n, col,
                 0, 0, radius * 2.0f * (float)M_PI / sides, height, mat);
        }
        // cap
        osg::Vec3 c = base + osg::Vec3(0, 0, height);
        for (int i = 0; i < sides; ++i)
        {
            float a0 = 2.0f * (float)M_PI * i / sides;
            float a1 = 2.0f * (float)M_PI * (i + 1) / sides;
            osg::Vec3 p0 = base + osg::Vec3(std::cos(a0), std::sin(a0), 0) * radius + up * height;
            osg::Vec3 p1 = base + osg::Vec3(std::cos(a1), std::sin(a1), 0) * radius + up * height;
            int i0 = mesh.addVertex(c, up, col, osg::Vec3(0, 0, mat));
            int i1 = mesh.addVertex(p1, up, col, osg::Vec3(radius, 0, mat));
            int i2 = mesh.addVertex(p0, up, col, osg::Vec3(0, radius, mat));
            mesh.addTriangle(i0, i1, i2);
        }
    }
};

// The prop library (barrel / crate / trap / buoy / rope / net / bench / lamp / boat ...), ported
// from the reference's own emitters, and the detail passes that dress the pier, the stall, the
// beach and the hut. Included here so every builder below shares one PropBuilder.
#include "props_detail.inc"
#include "props_scene.inc"

// ---------------------------------------------------------------- boardwalk
//
// Village.js:98 builds this from the foot of the pier steps up to the plaza with a centripetal
// Catmull-Rom spline, width 1.8 m and a deck that is the local maximum of the ground under the
// deck plus 0.26 m (Boardwalk.js:16, :30-75). The old version here was a 3.4 m wide straight slab
// pinned at deck 2.25 m, so it was twice the reference's width, ran the wrong way (the reference
// curves away to the west) and did not follow the dune -- which is why the camera stood on a deck
// 0.5 m lower than the reference's 2.828 m.
namespace twBoardwalk
{
    struct Sample { float x, y, z; float yaw; float g; };
    static std::vector<Sample> g_s;
    static float g_deckAtStart = 0.0f;
    // Boardwalk path lights (Boardwalk.js:164-178): every `every` samples starting at 0.4*every,
    // alternating sides, placed `width/2 + 0.2` m off the centreline on the ground. The reference
    // main walk uses lightEvery 70 -> samples 28, 98, 168; the side paths pass 1e9 (none). The
    // positions are exposed so local_lights.inc can put the matching warm sources on them.
    struct PathLight { float x, y, z; };
    static std::vector<PathLight> g_lights;
    static void compute();
    static const std::vector<PathLight>& pathLights() { compute(); return g_lights; }

    static const float WIDTH = 1.8f;   // Village.js:100 opts.width
    static const float LIFT = 0.26f;   // Boardwalk.js:16 opts.lift
    static const float PITCH = 0.2f;   // Boardwalk.js:17 sample pitch

    // Uniform Catmull-Rom through the control points (the reference uses the centripetal variant;
    // over these six nearly-equally-spaced points the difference is a few centimetres of x).
    static inline float cr(float p0, float p1, float p2, float p3, float t)
    {
        const float t2 = t * t, t3 = t2 * t;
        return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    }

    // Reference control points -> local. First point: the foot of the pier's landward steps
    // (Pier.js info.stepFoot); the rest are Village.js:99 verbatim.
    static const float CTRL[][2] = {
        { 55.0f, -66.2f }, { 54.6f, -72.0f }, { 52.4f, -82.0f },
        { 48.4f, -92.0f }, { 44.8f, -100.5f }, { 42.6f, -107.2f },
    };
    static const int NCTRL = (int)(sizeof(CTRL) / sizeof(CTRL[0]));

    // Fills g_s. Costs a few thousand terrain samples, so it runs once, before the camera is placed.
    static void compute()
    {
        if (!g_s.empty()) return;
        // Dense polyline through the control points.
        std::vector<float> px, py;
        for (int i = 0; i < NCTRL - 1; ++i)
        {
            const float x0 = (i > 0) ? CTRL[i - 1][0] : CTRL[0][0];
            const float y0 = (i > 0) ? CTRL[i - 1][1] : CTRL[0][1];
            const float x1 = CTRL[i][0], y1 = CTRL[i][1];
            const float x2 = CTRL[i + 1][0], y2 = CTRL[i + 1][1];
            const float x3 = (i + 2 < NCTRL) ? CTRL[i + 2][0] : CTRL[NCTRL - 1][0];
            const float y3 = (i + 2 < NCTRL) ? CTRL[i + 2][1] : CTRL[NCTRL - 1][1];
            const float len = std::sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
            const int n = std::max(4, (int)(len / PITCH));
            for (int k = 0; k < n; ++k)
            {
                const float t = (float)k / (float)n;
                px.push_back(twWorldX(cr(x0, x1, x2, x3, t)));
                py.push_back(cr(y0, y1, y2, y3, t));
            }
        }
        px.push_back(twWorldX(CTRL[NCTRL - 1][0]));
        py.push_back(CTRL[NCTRL - 1][1]);

        const int n = (int)px.size();
        g_s.resize(n);
        std::vector<float> ground(n), deck(n);
        for (int i = 0; i < n; ++i)
        {
            const int i0 = std::max(0, i - 1), i1 = std::min(n - 1, i + 1);
            float tx = px[i1] - px[i0], ty = py[i1] - py[i0];
            const float tl = std::sqrt(tx * tx + ty * ty);
            if (tl > 1e-5f) { tx /= tl; ty /= tl; }
            else { tx = 0.0f; ty = 1.0f; }
            const float nx = -ty, ny = tx;
            float g = -1e9f;
            for (int k = -2; k <= 2; ++k)
            {
                const float o = (k * 0.5f) * WIDTH;     // -w/2 .. +w/2
                g = std::max(g, islandHeight(px[i] + nx * o, py[i] + ny * o));
            }
            ground[i] = g;
            g_s[i].x = px[i]; g_s[i].y = py[i]; g_s[i].g = g;
            g_s[i].yaw = std::atan2(tx, ty);
        }
        // Local max over +-4 samples (Boardwalk.js:53-62) then three smoothing passes, never closer
        // than 12 cm to the ground (Boardwalk.js:64-73).
        for (int i = 0; i < n; ++i)
        {
            float m = -1e9f;
            for (int k = std::max(0, i - 4); k <= std::min(n - 1, i + 4); ++k) m = std::max(m, ground[k]);
            deck[i] = m + LIFT;
        }
        for (int pass = 0; pass < 3; ++pass)
        {
            std::vector<float> nd(deck);
            for (int i = 0; i < n; ++i)
            {
                float sum = 0.0f; int c = 0;
                for (int k = std::max(0, i - 6); k <= std::min(n - 1, i + 6); ++k) { sum += deck[k]; ++c; }
                nd[i] = std::max(sum / c, ground[i] + 0.12f);
            }
            deck.swap(nd);
        }
        // The first metre and a half ramps to the pier step foot's height (opts.startY).
        for (int i = 0; i < n; ++i) g_s[i].z = deck[i];

        // Height of the deck under the reference's player start, which is what the eye stands on.
        g_deckAtStart = deck[0];
        float best = 1e9f;
        const int nCtrl = (int)(sizeof(CTRL) / sizeof(CTRL[0]));
        (void)nCtrl;
        for (int i = 0; i < n; ++i)
        {
            const float dx = g_s[i].x - twWorldX(53.6f), dy = g_s[i].y - (-77.0f);
            const float d = dx * dx + dy * dy;
            if (d < best) { best = d; g_deckAtStart = g_s[i].z; }
        }
        OSG_NOTICE << "[Tidewater] boardwalk: " << n << " samples, length ~" << (n * PITCH)
                   << " m, deck at the start (ref 53.6,-77) = " << g_deckAtStart << " m" << std::endl;
    }

    // Deck height at a local (x, y): nearest sample. Used to place the camera and the props that
    // stand on the walk.
    static float deckAt(float x, float y)
    {
        compute();
        float best = 1e9f, z = 0.0f;
        for (size_t i = 0; i < g_s.size(); ++i)
        {
            const float dx = g_s[i].x - x, dy = g_s[i].y - y;
            const float d = dx * dx + dy * dy;
            if (d < best) { best = d; z = g_s[i].z; }
        }
        return z;
    }

    // Deck height where the walker can actually stand on the 1.8 m ribbon. deckAt() above returns
    // the nearest sample no matter how far away it is (it is used to place props that sit ON the
    // walk), so it cannot answer "is there a deck under my feet" -- this one can. -1e9 = no deck.
    static float walkDeckAt(float x, float y)
    {
        compute();
        float best = 1e9f, z = 0.0f;
        for (size_t i = 0; i < g_s.size(); ++i)
        {
            const float dx = g_s[i].x - x, dy = g_s[i].y - y;
            const float d = dx * dx + dy * dy;
            if (d < best) { best = d; z = g_s[i].z; }
        }
        const float half = WIDTH * 0.5f + 0.12f;   // a little lip so the edge is not a trap
        return (best <= half * half) ? z : -1e9f;
    }

    static osg::Node* build()
    {
        compute();
        PropBuilder B;
        std::mt19937 rng(77123u);
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        const float half = WIDTH * 0.5f;
        // One continuous ribbon between consecutive samples. Separate 0.18 m boards at the 0.2 m
        // pitch turned the whole walk into shadow-acne stripes (a 2048 shadow map cannot resolve
        // 2 cm gaps) and the reference's deck is a continuous surface with its plank pattern in the
        // material anyway. v runs along the walk, u across it.
        float vRun = 0.0f;
        for (size_t i = 0; i + 1 < g_s.size(); ++i)
        {
            const Sample& a = g_s[i];
            const Sample& b = g_s[i + 1];
            const osg::Vec3 ra(std::cos(a.yaw), -std::sin(a.yaw), 0.0f);
            const osg::Vec3 rb(std::cos(b.yaw), -std::sin(b.yaw), 0.0f);
            float k = 0.86f + 0.26f * u(rng);
            const float r0 = u(rng);
            if (r0 < 0.10f) k *= 0.74f;
            else if (r0 > 0.93f) k *= 1.14f;
            const osg::Vec4 tone(osg::Vec3(0.430f, 0.385f, 0.320f) * k, 1.0f);
            const osg::Vec3 A0(a.x - ra.x() * half, a.y - ra.y() * half, a.z - 0.045f);
            const osg::Vec3 A1(a.x + ra.x() * half, a.y + ra.y() * half, a.z - 0.045f);
            const osg::Vec3 B1(b.x + rb.x() * half, b.y + rb.y() * half, b.z - 0.045f);
            const osg::Vec3 B0(b.x - rb.x() * half, b.y - rb.y() * half, b.z - 0.045f);
            const float seg = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
            const osg::Vec3 n(0, 0, 1);
            const int i0 = B.mesh.addVertex(A0, n, tone, osg::Vec3(0.0f, vRun, 0.0f));
            const int i1 = B.mesh.addVertex(A1, n, tone, osg::Vec3(WIDTH, vRun, 0.0f));
            const int i2 = B.mesh.addVertex(B1, n, tone, osg::Vec3(WIDTH, vRun + seg, 0.0f));
            const int i3 = B.mesh.addVertex(B0, n, tone, osg::Vec3(0.0f, vRun + seg, 0.0f));
            B.mesh.addTriangle(i0, i1, i2);
            B.mesh.addTriangle(i0, i2, i3);
            vRun += seg;
        }
        // Posts on both edges, every 1.8 m, down to the sand.
        for (size_t i = 0; i < g_s.size(); i += 9)
        {
            const Sample& s = g_s[i];
            const osg::Vec3 r(std::cos(s.yaw), -std::sin(s.yaw), 0.0f);
            for (int sg = -1; sg <= 1; sg += 2)
            {
                const float px = s.x + r.x() * sg * (half + 0.02f);
                const float py = s.y + r.y() * sg * (half + 0.02f);
                const float g = islandHeight(px, py);
                const float top = s.z - 0.19f;
                if (top - g < 0.05f) continue;
                B.cylinder(osg::Vec3(px, py, g - 0.25f), 0.075f, top - g + 0.25f, 6,
                           osg::Vec4(0.185f, 0.145f, 0.100f, 1), 0.0f);
            }
        }
        // Low path lights: the reference's main boardwalk (Village.js:98, lightEvery 70) gets one
        // every 14 m from 5.6 m, alternating sides. The first one is the lantern on the right edge
        // of the walk in the village view (and the warm pool on the sand at night); the port had
        // the boardwalk and its lights table but no fixtures here at all.
        // Reference sample indices are 28 / 98 / 168 from the reference's step foot (ref z ~ -65.2);
        // this boardwalk starts at ref z = -66.2, so the same world positions along the shared
        // curve are ~1 m earlier: samples 24 / 94 / 164. (Checked in the frame: sample 28 put the
        // lantern at 1045,871 vs the reference's 999,898; sample 20 at 945,962; 24 lands on 999,898
        // to within ~8 px, and the warm pool around it matches.)
        {
            const float halfO = half + 0.2f;
            const size_t n = g_s.size();
            static const float kEvery = 70.0f;
            int side = 1;
            for (size_t i = 24; i + 10 < n; i += (size_t)kEvery)
            {
                const Sample& s = g_s[i];
                const osg::Vec3 r(std::cos(s.yaw), -std::sin(s.yaw), 0.0f);
                const float px = s.x + r.x() * (float)side * halfO;
                const float py = s.y + r.y() * (float)side * halfO;
                const float g = islandHeight(px, py);
                const osg::Vec3 c = twProp::pathLight(B, osg::Vec3(px, py, g - 0.25f),
                                                      0.35f + 0.17f * (float)i);
                g_lights.push_back({ c.x(), c.y(), c.z() });
                side = -side;
            }
        }
        osg::Geometry* geom = B.mesh.finish();
        if (!geom) return 0;
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_Boardwalk");
        geode->addDrawable(geom);
        return geode.release();
    }
}

// ---------------------------------------------------------------- pier geometry
namespace twPier
{
    // WORLD.pier (src/world/WorldLayout.js:12-20). Local x is the reference's -x, so every x here
    // goes through twWorldX(); the 閸?offsets below are local and need no further mapping.
    static const float X = twWorldX(55.0f);
    static const float DECK = 2.30f;
    static const float HALF_W = 1.30f;
    static const float Y0 = -64.0f;         // dry sand
    static const float Y1 = 40.0f;          // 4 m of water
    static const float HEAD_Y0 = 33.0f;
    static const float HEAD_HALF = 7.0f;
    static const float RAIL_H = 1.02f;

    // Walkable deck height at a local (x, y): the pier run plus the wider T-head, matching the two
    // deck slabs build() lays down. -1e9 means "not over the pier" (the walker then uses the sand).
    static float walkDeckAt(float x, float y)
    {
        const float dx = std::fabs(x - X);
        const bool onRun  = (dx <= HALF_W) && (y >= Y0) && (y <= HEAD_Y0);
        const bool onHead = (dx <= HEAD_HALF) && (y >= HEAD_Y0 - 0.5f) && (y <= Y1);
        return (onRun || onHead) ? DECK : -1e9f;
    }

    static osg::Vec4 plankTone(std::mt19937& rng, bool grey)
    {
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        float k = 0.86f + 0.26f * u(rng);
        // A few boards are replacements, a few are tar-dark. Uniform tone is what makes procedural
        // timber read as a painted slab.
        float r = u(rng);
        if (r < 0.10f) k *= 0.74f;
        else if (r > 0.93f) k *= 1.14f;
        // The reference's decking has weathered to the same pale grey-tan as the boardwalk: the
        // measured pier_deck patch in the bench frame is (190,176,155). The old warm
        // (0.415,0.330,0.240) read as varnished brown, and it was the largest hue error left on the
        // pier after the rails went in.
        const osg::Vec3 base = grey ? osg::Vec3(0.470f, 0.420f, 0.350f)
                                    : osg::Vec3(0.430f, 0.385f, 0.320f);
        return osg::Vec4(base * k, 1.0f);
    }

    static void post(PropBuilder& B, float x, float y, float z0, float z1, float r,
                     const osg::Vec4& col)
    {
        B.cylinder(osg::Vec3(x, y, z0), r, z1 - z0, 8, col, 0.0f);
    }

    static osg::Node* build()
    {
        PropBuilder B;
        std::mt19937 rng(424242u);
        std::uniform_real_distribution<float> u(0.0f, 1.0f);

        // The boardwalk behind the pier is its own object now (twBoardwalk above): it follows the
        // reference spline and the dune, so it cannot be a single slab here.

        // ------------------------------------------------------------------------- deck planks
        // Deck slabs: pier run and the wider T-head, both flat on top.
        B.box(osg::Vec3(X, (Y0 + HEAD_Y0) * 0.5f, DECK - 0.05f),
              osg::Vec3(HALF_W, (HEAD_Y0 - Y0) * 0.5f, 0.05f), plankTone(rng, false), 0.0f, 0);
        B.box(osg::Vec3(X, (HEAD_Y0 + Y1) * 0.5f, DECK - 0.05f),
              osg::Vec3(HEAD_HALF, (Y1 - HEAD_Y0) * 0.5f, 0.05f), plankTone(rng, false), 0.0f, 0);

        // ---------------------------------------------------------------------- stringers + caps
        for (int s = -1; s <= 1; ++s)
        {
            B.box(osg::Vec3(X + s * 1.05f, (Y0 + HEAD_Y0) * 0.5f, DECK - 0.17f),
                  osg::Vec3(0.075f, (HEAD_Y0 - Y0) * 0.5f, 0.105f),
                  osg::Vec4(0.300f, 0.245f, 0.170f, 1), 0.0f, 1);
        }
        // head frame
        B.box(osg::Vec3(X, (HEAD_Y0 + Y1) * 0.5f, DECK - 0.17f),
              osg::Vec3(HEAD_HALF - 0.15f, (Y1 - HEAD_Y0) * 0.5f, 0.105f),
              osg::Vec4(0.300f, 0.245f, 0.170f, 1), 0.0f, 1);

        // ------------------------------------------------------------------------------ piles
        // The walkway piles (both faces of every bent, to the cap beam or up past the deck) are
        // placed by twPierDetail::add below, from Pier.js's bent list, so the rail posts and the
        // piles cannot drift apart. Only the T-head's own rows are built here.
        for (float y = HEAD_Y0 + 0.6f; y < Y1; y += 3.0f)
            for (int s = -1; s <= 1; s += 2)
            {
                float px = X + s * (HEAD_HALF - 0.25f);
                float g = islandHeight(px, y);
                post(B, px, y, g - 1.6f, DECK - 0.06f, 0.15f,
                     osg::Vec4(0.300f, 0.260f, 0.210f, 1));
            }

        // ------------------------------------------------------------------------ reference detail
        // Rails, lamps, the arch and its sign, the T-head's bollards/tyres/bench/table/clutter.
        twPierDetail::add(B, rng);

        // ---------------------------------------------------------------------- T-head railings
        // Pier.js:488-505: south edge, the west edge in two runs, and the north edge split around
        // the walkway's mouth. (The walkway's own rails come from twPierDetail.)
        twPierDetail::headRail(B, X - HEAD_HALF, Y1 - 0.25f, X + HEAD_HALF, Y1 - 0.25f, 0.0f);
        twPierDetail::headRail(B, X - HEAD_HALF, HEAD_Y0 + 0.25f, X - HEAD_HALF, Y1 - 0.25f, 1.0f);
        twPierDetail::headRail(B, X - HEAD_HALF, HEAD_Y0 + 0.25f, X - 2.0f, HEAD_Y0 + 0.25f, 0.0f);
        twPierDetail::headRail(B, X + 2.0f, HEAD_Y0 + 0.25f, X + HEAD_HALF, HEAD_Y0 + 0.25f, 0.0f);


        osg::Geometry* geom = B.mesh.finish();
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("Tidewater_Pier");
        geode->addDrawable(geom);
        return geode.release();
    }

}

static osg::Node* createPier()
{
    return twPier::build();
}


// A pitched roof: two planes with a ridge along X, plus the two triangular gable ends. Reused by
// both huts; the pier itself only has the flat entrance arch.
static void propRoof(PropBuilder& B, const osg::Vec3& c, float halfX, float halfY,
                     float eave, float ridge, const osg::Vec3& col, bool corrugated)
{
    const float mat = corrugated ? 2.0f : 1.0f;
    const float r = ridge - eave;
    // South plane (y < centre): eave -> ridge. The four corners must be in plane order; the old
    // version put the eave at the ridge's y and vice versa, which drew a bow-tie.
    {
        osg::Vec3 n = osg::Vec3(0, -r, halfY); n.normalize();
        B.quad(osg::Vec3(c.x() - halfX, c.y() - halfY, eave),
               osg::Vec3(c.x() + halfX, c.y() - halfY, eave),
               osg::Vec3(c.x() + halfX, c.y(), ridge),
               osg::Vec3(c.x() - halfX, c.y(), ridge),
               n, osg::Vec4(col, 1.0f), 0, 0, halfX * 2.0f, halfY, mat);
    }
    {
        osg::Vec3 n = osg::Vec3(0, r, halfY); n.normalize();
        B.quad(osg::Vec3(c.x() + halfX, c.y() + halfY, eave),
               osg::Vec3(c.x() - halfX, c.y() + halfY, eave),
               osg::Vec3(c.x() - halfX, c.y(), ridge),
               osg::Vec3(c.x() + halfX, c.y(), ridge),
               n, osg::Vec4(col, 1.0f), 0, 0, halfX * 2.0f, halfY, mat);
    }
    // gable ends
    for (int s = -1; s <= 1; s += 2)
    {
        float x = c.x() + s * halfX;
        osg::Vec3 n(s, 0, 0);
        osg::Vec4 wc(col * 0.82f, 1.0f);
        int i0 = B.mesh.addVertex(osg::Vec3(x, c.y() - halfY, eave), n, wc, osg::Vec3(0, 0, 1));
        int i1 = B.mesh.addVertex(osg::Vec3(x, c.y() + halfY, eave), n, wc, osg::Vec3(halfY * 2, 0, 1));
        int i2 = B.mesh.addVertex(osg::Vec3(x, c.y(), ridge), n, wc, osg::Vec3(halfY, 1, 1));
        if (s > 0) B.mesh.addTriangle(i0, i1, i2);
        else B.mesh.addTriangle(i1, i0, i2);
    }
}

// ---------------------------------------------------------------- the buildings that frame the
//                                                                    title frame
//
// Both are built in their own object space (x across, y toward the front, z up) and then placed with
// a MatrixTransform, so the reference yaw is applied without a transformed builder. The reference
// yaw is negated: mirroring x reverses the sense of a rotation about the vertical axis.

static osg::Node* placeGeom(osg::Geometry* geom, float refX, float refZ, float z, float refYaw)
{
    osg::Vec3Array* v = dynamic_cast<osg::Vec3Array*>(geom->getVertexArray());
    osg::Vec3Array* n = dynamic_cast<osg::Vec3Array*>(geom->getNormalArray());
    const osg::Matrixd rot = osg::Matrixd::rotate(-refYaw, osg::Vec3d(0, 0, 1));
    // OSG multiplies row vectors (v * M), so the rotation must come first in the product for it to
    // act about the object origin and then translate.
    const osg::Matrixd m = rot * osg::Matrixd::translate(twWorldX(refX), refZ, z);
    if (v)
    {
        for (size_t i = 0; i < v->size(); ++i)
        {
            osg::Vec3d p((*v)[i]);
            p = p * m;
            (*v)[i] = osg::Vec3((float)p.x(), (float)p.y(), (float)p.z());
        }
        v->dirty();
    }
    if (n)
    {
        for (size_t i = 0; i < n->size(); ++i)
        {
            osg::Vec3d q((*n)[i]);
            q = q * rot;
            q.normalize();
            (*n)[i] = osg::Vec3((float)q.x(), (float)q.y(), (float)q.z());
        }
        n->dirty();
    }
    geom->dirtyBound();
    OSG_NOTICE << "[Tidewater] placed geom bound c=" << geom->getBound().center() << " r=" << geom->getBound().radius() << std::endl;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(geom);
    return geode.release();
}

// A gable roof with the ridge along y, so the gable triangle faces -y: the reference's
// roof: 'gableFront'. Eave at z = eave, ridge at z = ridge, 0.42 m overhang.
static void gableRoofY(PropBuilder& B, float halfX, float halfY, float eave, float ridge,
                       const osg::Vec4& col, float over)
{
    const float hx = halfX + over, hy = halfY + over;
    const float rise = ridge - eave;
    for (int s = -1; s <= 1; s += 2)
    {
        osg::Vec3 n(s * rise, 0.0f, hx); n.normalize();
        B.quad(osg::Vec3(0, -hy, ridge), osg::Vec3(0, hy, ridge),
               osg::Vec3(s * hx, hy, eave), osg::Vec3(s * hx, -hy, eave),
               n, col, 0, 0, hy * 2.0f, hx, 2.0f);
    }
    for (int s = -1; s <= 1; s += 2)
    {
        osg::Vec3 n(0.0f, s, 0.0f);
        osg::Vec4 wc(col.x() * 1.25f, col.y() * 1.25f, col.z() * 1.25f, 1.0f);
        int i0 = B.mesh.addVertex(osg::Vec3(-halfX, s * halfY, eave), n, wc, osg::Vec3(0, 0, 1));
        int i1 = B.mesh.addVertex(osg::Vec3(halfX, s * halfY, eave), n, wc, osg::Vec3(halfX * 2, 0, 1));
        int i2 = B.mesh.addVertex(osg::Vec3(0, s * halfY, ridge), n, wc, osg::Vec3(halfX, 1, 1));
        if (s > 0) B.mesh.addTriangle(i0, i1, i2);
        else B.mesh.addTriangle(i1, i0, i2);
    }
    B.box(osg::Vec3(0, 0, ridge + 0.02f), osg::Vec3(0.08f, hy, 0.045f), col * 1.1f, 0.0f, 1);
    for (int s = -1; s <= 1; s += 2)
        B.box(osg::Vec3(s * hx, 0, eave - 0.05f), osg::Vec3(0.03f, hy, 0.05f),
              osg::Vec4(0.95f, 0.94f, 0.90f, 1), 0.0f, 1);
}

// S1, the pale-blue stilt hut at the top of the beach -- Village.js:167 verbatim:
//   x 67.8, z -64.6, yaw 0.05, w 4.0, d 4.2, floorY 3.0, foundation 'stilts',
//   roof 'gableFront' rust metal, wall PASTELS.sea, trim T.white, accent T.red (shutters),
//   porch { depth 1.6, rail 'x' }, buoys 1.
static osg::Node* buildStiltHut()
{
    PropBuilder B;
    const osg::Vec4 wall(0.416f, 0.651f, 0.722f, 1);    // PASTELS.sea   0x6aa6b8
    const osg::Vec4 trim(0.953f, 0.937f, 0.902f, 1);    // TRIMS.white   0xf3efe6
    const osg::Vec4 accent(0.659f, 0.275f, 0.227f, 1);  // TRIMS.red     0xa8463a
    // ROOFS.rust 0x8a5a40 -> linear. The old value was the sRGB triple used as an albedo, which is
    // why the roof rendered as pale beige instead of the reference's orange-brown rust.
    const osg::Vec4 roofC(0.253f, 0.106f, 0.052f, 1);
    const osg::Vec4 deckC(0.42f, 0.365f, 0.30f, 1);
    const float W = 4.0f, D = 4.2f, hw = W * 0.5f, hd = D * 0.5f;
    const float wallH = 2.45f;

    // Stilts down into the sand (the floor slab sits at the reference's floorY = 3.0 m).
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            B.box(osg::Vec3(sx * (hw - 0.22f), sy * (hd - 0.22f), -1.0f),
                  osg::Vec3(0.11f, 0.11f, 1.05f), osg::Vec4(0.60f, 0.57f, 0.52f, 1), 0.0f, 2);
    B.box(osg::Vec3(0, 0, -0.06f), osg::Vec3(hw + 0.15f, hd + 0.15f, 0.07f), deckC, 0.0f, 0);
    B.box(osg::Vec3(0, 0, -0.16f), osg::Vec3(hw + 0.1f, hd + 0.1f, 0.06f), deckC * 0.8f, 0.0f, 1);

    // Board-and-batten walls with white corner boards.
    B.box(osg::Vec3(0, -hd, wallH * 0.5f), osg::Vec3(hw, 0.05f, wallH * 0.5f), wall, 1.0f, 0);
    B.box(osg::Vec3(0, hd, wallH * 0.5f), osg::Vec3(hw, 0.05f, wallH * 0.5f), wall, 1.0f, 0);
    B.box(osg::Vec3(-hw, 0, wallH * 0.5f), osg::Vec3(0.05f, hd, wallH * 0.5f), wall, 1.0f, 1);
    B.box(osg::Vec3(hw, 0, wallH * 0.5f), osg::Vec3(0.05f, hd, wallH * 0.5f), wall, 1.0f, 1);
    for (float x = -hw + 0.4f; x < hw - 0.1f; x += 0.4f)
        B.box(osg::Vec3(x, -hd - 0.055f, wallH * 0.5f), osg::Vec3(0.022f, 0.012f, wallH * 0.5f),
              wall * 0.86f, 0.0f, 2);
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            B.box(osg::Vec3(sx * hw, sy * hd, wallH * 0.5f),
                  osg::Vec3(0.075f, 0.075f, wallH * 0.5f + 0.02f), trim, 0.0f, 2);

    // Window with a white frame and two red shutters. The reference camera sees S1 from the
    // south-east, so the windowed wall is its +x (seaward) side and the porch runs along +y.
    const float wx0 = hw + 0.065f, wy0 = -0.15f, wz = 1.40f;
    B.box(osg::Vec3(wx0, wy0, wz), osg::Vec3(0.035f, 0.54f, 0.62f), trim, 1.0f, 1);
    B.box(osg::Vec3(wx0 + 0.03f, wy0, wz), osg::Vec3(0.02f, 0.43f, 0.51f),
          osg::Vec4(0.105f, 0.135f, 0.12f, 1), 1.0f, 1);
    B.box(osg::Vec3(wx0 + 0.045f, wy0, wz), osg::Vec3(0.02f, 0.012f, 0.51f), trim, 1.0f, 1);
    B.box(osg::Vec3(wx0 + 0.045f, wy0, wz), osg::Vec3(0.02f, 0.43f, 0.012f), trim, 1.0f, 1);
    for (int s = -1; s <= 1; s += 2)
        B.box(osg::Vec3(wx0 + 0.05f, wy0 + s * 0.64f, wz), osg::Vec3(0.02f, 0.135f, 0.58f),
              accent, 0.0f, 1);
    // Porch along the seaward side (+y): 1.6 m deep, X-braced rail, posts up to the eave, and the
    // stair down to the sand that the reference's title frame shows (Village.js S1 porch: depth 1.6,
    // rail 'x'; Buildings.js builds a stair to grade off every porch).
    {
        const float py = hd + 0.8f, ph = 0.30f;
        B.box(osg::Vec3(0, hd + 0.8f, ph - 0.06f), osg::Vec3(hw, 0.8f, 0.06f), deckC, 0.0f, 0);
        // porch posts: from the porch deck to the eave edge, square, white
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = 0; sy <= 1; ++sy)
            {
                const float px = sx * (hw - 0.06f), pz2 = hd + (sy ? 1.55f : 0.06f);
                B.box(osg::Vec3(px, pz2, (2.38f + ph) * 0.5f),
                      osg::Vec3(0.065f, 0.065f, (2.38f - ph) * 0.5f), trim, 0.0f, 2);
            }
        // the eave fascia across the posts
        B.box(osg::Vec3(0, hd + 0.80f, 2.40f), osg::Vec3(hw + 0.05f, 0.82f, 0.05f), trim, 0.0f, 1);
        for (int sx = -1; sx <= 1; sx += 2)
        {
            for (int b = 0; b < 2; ++b)
            {
                const float y0 = hd + 0.06f + b * 0.76f, y1 = y0 + 0.70f;
                B.quad(osg::Vec3(sx * (hw - 0.05f), y0, 0.30f), osg::Vec3(sx * (hw - 0.05f), y1, 0.30f),
                       osg::Vec3(sx * (hw - 0.05f), y1, 0.92f), osg::Vec3(sx * (hw - 0.05f), y0, 0.92f),
                       osg::Vec3(sx, 0, 0), trim * 0.98f, 0, 0, 1, 1, 0.0f);
                B.box(osg::Vec3(sx * (hw - 0.05f), (y0 + y1) * 0.5f, 0.94f),
                      osg::Vec3(0.035f, 0.36f, 0.035f), trim, 0.0f, 2);
            }
        }
        B.box(osg::Vec3(0, py, 0.30f), osg::Vec3(hw, 0.035f, 0.035f), trim, 0.0f, 2);
        // ---- a straight flight down to the sand off the porch's seaward end. The foot runs past
        // the sand line on purpose: the dune under the porch is 1.5 m below the floor slab and an
        // exactly-terminated flight left a visible gap under the last tread.
        {
            const float x0 = hw + 0.05f, top = ph - 0.02f, bottom = -1.95f;
            const int nR = 9;
            const float run = 0.28f, drop = (top - bottom) / nR;
            for (int k = 0; k < nR; ++k)
            {
                const float zz = top - drop * (k + 0.5f);
                B.box(osg::Vec3(x0 + run * (k + 0.5f), hd + 1.05f, zz),
                      osg::Vec3(run * 0.5f, 0.40f, 0.028f), deckC, 1.0f, 0);
            }
            for (int s = -1; s <= 1; s += 2)
            {
                const float sy2 = hd + 1.05f + s * 0.40f;
                B.beam(osg::Vec3(x0, sy2, top - 0.06f), osg::Vec3(x0 + run * nR, sy2, bottom),
                       0.035f, 0.10f, trim, 1.0f);
            }
            // handrail on the outboard side only
            const float sy2 = hd + 1.05f + 0.40f;
            B.beam(osg::Vec3(x0 + 0.1f, sy2, top + 0.85f),
                   osg::Vec3(x0 + run * nR - 0.1f, sy2, bottom + 0.85f),
                   0.025f, 0.025f, trim, 1.0f);
            B.box(osg::Vec3(x0 + 0.12f, sy2, top + 0.43f), osg::Vec3(0.022f, 0.022f, 0.42f), trim, 1.0f);
        }
        // ---- cross bracing under the floor between the stilts
        for (int sx = -1; sx <= 1; sx += 2)
        {
            B.beam(osg::Vec3(sx * (hw - 0.22f), -(hd - 0.22f), -1.2f),
                   osg::Vec3(sx * (hw - 0.22f), (hd - 0.22f), -0.25f), 0.04f, 0.06f,
                   osg::Vec4(0.42f, 0.39f, 0.35f, 1), 1.0f);
            B.beam(osg::Vec3(sx * (hw - 0.22f), (hd - 0.22f), -1.2f),
                   osg::Vec3(sx * (hw - 0.22f), -(hd - 0.22f), -0.25f), 0.04f, 0.06f,
                   osg::Vec4(0.42f, 0.39f, 0.35f, 1), 1.0f);
        }
        for (int sy = -1; sy <= 1; sy += 2)
            B.beam(osg::Vec3(-(hw - 0.22f), sy * (hd - 0.22f), -1.2f),
                   osg::Vec3(hw - 0.22f, sy * (hd - 0.22f), -0.25f), 0.04f, 0.06f,
                   osg::Vec4(0.42f, 0.39f, 0.35f, 1), 1.0f);
    }

    gableRoofY(B, hw, hd, wallH, wallH + 1.25f, roofC, 0.42f);

    osg::Geometry* geom = B.mesh.finish();
    if (!geom) return 0;
    return placeGeom(geom, 67.8f, -64.6f, 3.0f, 0.05f);   // Village.js:167
}

// Joe's fish stand -- FishStand.js:20 STAND { x 49.9, z -74.6, yaw 1.45 }, built in the same
// object frame as FishStand.js:212 buildStallKit (2.6 m wide across x, 1.6 m deep along y with the
// counter at +y, z up) and then placed. The body is the reference's kit; the painted sign, the
// chalkboard and the scale's dial are in the scan geometry because they need signs.png.
static osg::Node* buildFishStand()
{
    std::mt19937 rng(50021u);
    PropBuilder B;
    twStall::add(B, rng);
    const osg::Matrixd m = twStall::matrix();
    MeshBuilder dst;
    appendTransformed(dst, B.mesh, m);
    osg::Geometry* geom = dst.finish();
    if (!geom) return 0;
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("Tidewater_FishStand");
    geode->addDrawable(geom);
    // wood.frag's stall-only local occlusion / roof rib pitch (0 on every other wood.frag group).
    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->addUniform(new osg::Uniform("twStall", 1.0f));
    return geode.release();
}


static osg::Node* createHuts()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Buildings");
    if (osg::Node* hut = buildStiltHut()) group->addChild(hut);
    if (osg::Node* stand = buildFishStand()) group->addChild(stand);
    return group.release();
}

// The boardwalk on its own, with the pier's material and (in tidewater_main.cpp) in the
// receiving-only group: as a caster its 4 cm ribbon self-shadowed into stripes.
static osg::Node* createBoardwalk()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_BoardwalkGroup");
    if (osg::Node* n = twBoardwalk::build()) group->addChild(n);
    osg::Program* program = createProgram("wood.vert", "wood.frag");
    if (program)
    {
        osg::StateSet* ss = group->getOrCreateStateSet();
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
        applyCommonUniforms(ss);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    }
    return group.release();
}

static osg::Node* createProps()
{
    osg::ref_ptr<osg::Group> group = new osg::Group;
    group->setName("Tidewater_Props");
    osg::Node* pier = createPier();
    osg::Node* huts = createHuts();
    if (pier) group->addChild(pier);
    if (huts) group->addChild(huts);

    // The beach: boats, the rope fence, buoys, net racks, the crate/trap/barrel clusters.
    {
        std::mt19937 rng(90210u);
        PropBuilder B;
        twBeach::add(B, rng);
        if (osg::Geometry* geom = B.mesh.finish())
        {
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName("Tidewater_Beach");
            geode->addDrawable(geom);
            group->addChild(geode.get());
        }
    }

    // The photoscanned props and the painted sign panels: their own program and the two atlases.
    {
        MeshBuilder mb;
        twScan::load(twScan::DIR);
        twScan::build(mb);
        twStall::addSigns(mb);
        if (osg::Geometry* geom = mb.finish())
        {
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName("Tidewater_ScannedProps");
            geode->addDrawable(geom);
            osg::Program* program = createProgram("prop.vert", "prop.frag");
            if (program)
            {
                osg::StateSet* ss = geode->getOrCreateStateSet();
                ss->setAttributeAndModes(program, osg::StateAttribute::ON);
                applyCommonUniforms(ss);
                ss->addUniform(new osg::Uniform("propAtlas", TU_PROP_ATLAS));
                ss->addUniform(new osg::Uniform("signAtlas", TU_SIGN_ATLAS));
                if (g_tex.propAtlas.valid())
                    ss->setTextureAttributeAndModes(TU_PROP_ATLAS, g_tex.propAtlas.get(),
                                                    osg::StateAttribute::ON);
                if (g_tex.signAtlas.valid())
                    ss->setTextureAttributeAndModes(TU_SIGN_ATLAS, g_tex.signAtlas.get(),
                                                    osg::StateAttribute::ON);
            }
            group->addChild(geode.get());
        }
    }

    osg::Program* program = createProgram("wood.vert", "wood.frag");
    if (program)
    {
        osg::StateSet* ss = group->getOrCreateStateSet();
        ss->setAttributeAndModes(program, osg::StateAttribute::ON);
        applyCommonUniforms(ss);
        ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    }
    // Cost of the whole object set, once at load: the report quotes it instead of guessing.
    {
        struct Counter : public osg::NodeVisitor
        {
            int draws, verts, tris;
            Counter() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                        draws(0), verts(0), tris(0) {}
            void apply(osg::Geode& g)
            {
                for (unsigned i = 0; i < g.getNumDrawables(); ++i)
                {
                    osg::Geometry* geom = g.getDrawable(i)->asGeometry();
                    if (!geom) continue;
                    ++draws;
                    if (geom->getVertexArray()) verts += (int)geom->getVertexArray()->getNumElements();
                    for (unsigned k = 0; k < geom->getNumPrimitiveSets(); ++k)
                        tris += (int)geom->getPrimitiveSet(k)->getNumIndices() / 3;
                }
            }
        } count;
        group->accept(count);
        OSG_NOTICE << "[Tidewater] props: " << count.draws << " drawables, "
                   << count.verts << " vertices, " << count.tris << " triangles" << std::endl;
    }
    return group.release();
}

#endif

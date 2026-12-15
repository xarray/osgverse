// tw_gen_fish.h
// Faithful C++17 port of the reference Tidewater fish:
//   reference/src/world/Fish.js               -- the school layout (62 groups, 1996 individuals)
//   reference/src/world/fish/FishGeometry.js  -- the procedural fish (spine + sections + fins)
//   reference/src/world/fish/FishSpecies.js   -- the 21 species anatomy tables + skin colours
//   reference/src/world/fish/CreatureGeometry.js -- the rays and the turtle
//   reference/src/world/fish/FishMaterial.js  -- the counter-shaded skin colour baked per vertex
//   reference/src/world/ShoreField.js         -- the breaker exposure field the bay groups avoid
//   reference/src/world/Reef.js               -- floorHeightAt / anchors of the fish homes
//
// API:
//   twGen::FishResult r = generateFish( 7 );
//     r.bin           the TWFISH01 byte stream fish.inc loads (species, LOD table, vertex/index blocks)
//     r.groupsText    twfish_groups.txt (62 lines, 30 fields each: the reference's 29 group
//                     fields plus the trailing model/anatomy column)
//     r.species / r.groups / r.individuals   counts
//
// Ground truth: reference/tools_gen_fish.mjs, which runs the reference JavaScript unmodified and
// writes build/ref/twfish.bin + build/ref/twfish_groups.txt. tools/fish_check.cpp compares the two.
//
// TWFISH01 (identical layout to the tool; fish.inc's twFishLoad reads exactly this):
//   0    char[8] 'TWFISH01'
//   8    uint32  species count
//   12   uint32  reserved (0)
//   16   species records, 24 bytes each: char[16] name + 8 reserved bytes
//   ...  LOD table, species * 4 entries of 16 bytes: uint32 nv, ni, vertex offset, index offset
//        (offsets are absolute from the start of the file)
//   ...  vertex blocks (nv * 13 floats) and index blocks (ni * uint32), species major, LOD minor
//
// Vertex record (13 floats), in the MODEL LOCAL frame fish.inc's twFishBuild assumes
// (+Y = body axis with the head forward, +Z = up / dorsal, +X = lateral):
//   [0..2] position, [3..5] normal, [6..8] baked counter-shaded skin colour (LINEAR-sRGB
//   fractions, the reference's Color values: three runs with ColorManagement enabled, so
//   new THREE.Color(hex) linearizes the srgb hex through SRGBToLinear; the reference shader
//   consumes those linear values as they are), [9..12] the reference's aData.xyzw.
//   The reference model frame is (x lateral, y up, z along the body with the snout at z = +0.5),
//   so the export maps local = (x_ref, z_ref, y_ref) for both position and normal.
//
// The group table is the reference's own layout: TerrainData(7) -> computeShoreField(512) ->
// Reef placement (gen/tw_gen_reef.h) -> the reference's fitted spots. Only the group homes and
// their parameters are written; the individuals are re-simulated by fish.inc with its own RNG.
// The 30th (last) field is Fish.js sp.model, the anatomy model the geometry/colour use. sp.name
// (first field) is the behaviour name and differs for the whale escort, the remoras and the pier
// schools (pilot/juvenile -> jack, remora -> mullet, pierSnapper -> yellowtail, ...); fish.inc
// resolves the model by the model column and keeps the name only as a label.
//
// Numeric discipline: everything JS computes as a JS number is computed here as double in the
// same operation order; the only narrowing is the Float32Array stores the JS pipeline performs
// (positions / aData / normals / the shore field arrays) and those are reproduced explicitly with
// float. Ordering, RNG draw order and all expressions are copied from the JavaScript line by
// line: do not 'optimise' the arithmetic.
#ifndef TW_GEN_FISH_H
#define TW_GEN_FISH_H

#include "tw_gen_math.h"
#include "tw_gen_reef.h"
#include "tw_gen_terrain.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace twGen
{
namespace fish
{
    // ------------------------------------------------------------------------- model parts
    // FishGeometry.js PART
    enum PartId
    {
        P_BODY = 0, P_DORSAL1 = 1, P_DORSAL2 = 2, P_ANAL = 3, P_CAUDAL = 4, P_PECTORAL = 5,
        P_PELVIC = 6, P_FINLET = 7, P_EYE = 8, P_MOUTH = 9, P_FLESH = 10, P_ICE = 11,
        P_LEAF = 12, P_SHELL = 13, P_FILLET = 14, P_DISC = 15, P_WHIP = 16, P_CARAPACE = 17,
        P_SKIN = 18, P_FLIPPER = 19
    };

    // ------------------------------------------------------------------------- species tables
    struct P2 { double u, v; };
    struct FinSeg { double from, to; int rays, spiny; std::vector<P2> h; double rake0, rake1, notch; };
    struct PectoralDef { double u, y, len, base; int rays; int shape; double spread; };
    struct PelvicDef { bool has; double u, len; int rays; };
    struct CaudalDef { int shape; double len, span, fork; int rays; };
    struct FinletsDef { bool has; double from, to; int dorsal, ventral; };
    struct SpeciesDef
    {
        int pattern; double body, sec;
        std::vector<P2> top, bot, wid;
        struct { double corner, y, tip, protrude; } mouth;
        struct { double u, y, r; } eye;
        double opercle, scales, scaleVis, lateral, arch;
        std::vector<FinSeg> dorsal, anal;
        PectoralDef pectoral; PelvicDef pelvic; CaudalDef caudal; FinletsDef finlets;
        unsigned int iris; double irid, metal;
    };
    struct SkinDef { unsigned int back, flank, belly, fin, edge; double rough; };

// ---- generated from reference/src/world/fish/FishSpecies.js (SPECIES + SKIN + PATTERN) ----
enum SpeciesId { SP_SILVERSIDE, SP_CHROMIS, SP_GRUNT, SP_YELLOWTAIL, SP_TANG, SP_SERGEANT, SP_WRASSE, SP_PARROT, SP_ANGEL, SP_BARRACUDA, SP_REDSNAPPER, SP_GROUPER, SP_TUNA, SP_MAHI, SP_MULLET, SP_NEEDLEFISH, SP_JACK, SP_TARPON, SP_STINGRAY, SP_EAGLERAY, SP_TURTLE, SP_COUNT };
static const char* const SPECIES_NAMES[SP_COUNT] = { "silverside", "chromis", "grunt", "yellowtail", "tang", "sergeant", "wrasse", "parrot", "angel", "barracuda", "redSnapper", "grouper", "tuna", "mahi", "mullet", "needlefish", "jack", "tarpon", "stingray", "eagleRay", "turtle" };
static SpeciesDef SPECIES_TABLE[SP_COUNT] = {
    { /* silverside */
        0, 0.83, 2.0, // pattern, body, sec
        {{0.0,0.003},{0.03,0.016},{0.1,0.035},{0.25,0.058},{0.45,0.068},{0.65,0.056},{0.85,0.034},{1.0,0.026}},
        {{0.0,0.003},{0.03,0.014},{0.1,0.032},{0.25,0.055},{0.45,0.064},{0.65,0.05},{0.85,0.03},{1.0,0.024}},
        {{0.0,0.003},{0.05,0.016},{0.2,0.032},{0.4,0.036},{0.7,0.026},{1.0,0.013}},
        {0.07, 0.004, 0.006, 0.0}, // mouth
        {0.1, 0.014, 0.03}, // eye
        0.22, 0.02, 0.35, 0.05, 0.1, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.47,0.53,5,1,{{0.0,0.035},{1.0,0.02}},0.5,0.7,0.125},{0.63,0.74,9,0,{{0.0,0.04},{1.0,0.02}},0.6,0.9,0.015}},
        std::vector<FinSeg>{{0.58,0.78,12,0,{{0.0,0.035},{1.0,0.018}},0.6,0.9,0.015}},
        {0.2, 0.02, 0.1, 0.018, 10, 1, 0.4}, // pectoral
        {true, 0.45, 0.05, 5}, // pelvic
        {0, 0.17, 0.1, 0.5, 13}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        14211264, 0.8, 0.65
    },
    { /* chromis */
        1, 0.76, 2.1, // pattern, body, sec
        {{0.0,0.005},{0.03,0.03},{0.08,0.07},{0.16,0.12},{0.28,0.158},{0.42,0.168},{0.56,0.153},{0.7,0.118},{0.84,0.074},{1.0,0.05}},
        {{0.0,0.005},{0.03,0.024},{0.08,0.054},{0.16,0.09},{0.28,0.123},{0.42,0.133},{0.56,0.123},{0.7,0.098},{0.84,0.064},{1.0,0.045}},
        {{0.0,0.005},{0.05,0.03},{0.15,0.05},{0.3,0.058},{0.5,0.053},{0.7,0.04},{0.9,0.024},{1.0,0.02}},
        {0.06, 0.0, 0.004, 0.0}, // mouth
        {0.15, 0.05, 0.033}, // eye
        0.27, 0.028, 0.6, 0.55, 0.15, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.3,0.6,12,1,{{0.0,0.05},{0.3,0.075},{1.0,0.07}},0.35,0.5,0.16},{0.6,0.87,11,0,{{0.0,0.08},{0.5,0.085},{1.0,0.035}},0.6,1.1,0.015}},
        std::vector<FinSeg>{{0.56,0.62,2,1,{{0.0,0.04},{1.0,0.06}},0.4,0.5,0.1},{0.62,0.86,11,0,{{0.0,0.08},{0.4,0.085},{1.0,0.035}},0.6,1.1,0.015}},
        {0.3, -0.01, 0.17, 0.035, 17, 1, 0.45}, // pectoral
        {true, 0.33, 0.12, 6}, // pelvic
        {0, 0.24, 0.19, 0.35, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        4876952, 0.15, 0.15
    },
    { /* grunt */
        2, 0.81, 2.2, // pattern, body, sec
        {{0.0,0.005},{0.03,0.026},{0.08,0.055},{0.16,0.093},{0.28,0.13},{0.42,0.143},{0.56,0.135},{0.7,0.105},{0.84,0.068},{1.0,0.048}},
        {{0.0,0.005},{0.03,0.02},{0.08,0.042},{0.16,0.072},{0.28,0.1},{0.42,0.11},{0.56,0.103},{0.7,0.083},{0.84,0.058},{1.0,0.045}},
        {{0.0,0.005},{0.05,0.028},{0.15,0.05},{0.3,0.06},{0.5,0.056},{0.7,0.042},{0.9,0.026},{1.0,0.021}},
        {0.1, -0.012, -0.006, 0.0}, // mouth
        {0.14, 0.048, 0.026}, // eye
        0.28, 0.02, 0.5, 0.45, 0.15, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.31,0.6,12,1,{{0.0,0.05},{0.25,0.085},{1.0,0.045}},0.3,0.55,0.175},{0.6,0.84,15,0,{{0.0,0.055},{0.5,0.06},{1.0,0.03}},0.6,0.95,0.015}},
        std::vector<FinSeg>{{0.62,0.67,3,1,{{0.0,0.03},{1.0,0.055}},0.4,0.5,0.1},{0.67,0.84,8,0,{{0.0,0.065},{1.0,0.03}},0.6,0.9,0.015}},
        {0.31, -0.02, 0.16, 0.03, 16, 1, 0.4}, // pectoral
        {true, 0.34, 0.1, 6}, // pelvic
        {0, 0.19, 0.14, 0.55, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13148224, 0.25, 0.25
    },
    { /* yellowtail */
        3, 0.77, 2.1, // pattern, body, sec
        {{0.0,0.004},{0.03,0.02},{0.08,0.045},{0.16,0.074},{0.28,0.099},{0.42,0.108},{0.56,0.099},{0.7,0.077},{0.85,0.051},{1.0,0.037}},
        {{0.0,0.004},{0.03,0.016},{0.08,0.035},{0.16,0.058},{0.28,0.079},{0.42,0.089},{0.56,0.082},{0.7,0.063},{0.85,0.044},{1.0,0.034}},
        {{0.0,0.004},{0.05,0.02},{0.14,0.036},{0.28,0.047},{0.45,0.047},{0.65,0.038},{0.85,0.026},{1.0,0.017}},
        {0.1, -0.008, -0.003, 0.003}, // mouth
        {0.12, 0.038, 0.022}, // eye
        0.26, 0.016, 0.45, 0.42, 0.12, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.33,0.6,10,1,{{0.0,0.04},{0.3,0.06},{1.0,0.04}},0.35,0.55,0.15},{0.6,0.83,13,0,{{0.0,0.045},{1.0,0.025}},0.6,0.95,0.015}},
        std::vector<FinSeg>{{0.62,0.66,3,1,{{0.0,0.025},{1.0,0.04}},0.4,0.5,0.1},{0.66,0.82,9,0,{{0.0,0.05},{1.0,0.025}},0.6,0.9,0.015}},
        {0.3, -0.015, 0.15, 0.025, 15, 1, 0.4}, // pectoral
        {true, 0.34, 0.09, 6}, // pelvic
        {0, 0.23, 0.165, 0.36, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        14198832, 0.35, 0.3
    },
    { /* tang */
        4, 0.8, 2.0, // pattern, body, sec
        {{0.0,0.006},{0.03,0.04},{0.08,0.1},{0.16,0.16},{0.28,0.21},{0.42,0.232},{0.56,0.22},{0.7,0.17},{0.84,0.095},{1.0,0.042}},
        {{0.0,0.006},{0.03,0.035},{0.08,0.085},{0.16,0.14},{0.28,0.19},{0.42,0.215},{0.56,0.205},{0.7,0.16},{0.84,0.09},{1.0,0.04}},
        {{0.0,0.005},{0.05,0.025},{0.15,0.04},{0.3,0.046},{0.5,0.043},{0.7,0.033},{0.9,0.02},{1.0,0.015}},
        {0.04, 0.006, 0.006, 0.0}, // mouth
        {0.17, 0.085, 0.026}, // eye
        0.27, 0.0, 0.0, 0.75, 0.1, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.22,0.4,9,1,{{0.0,0.04},{1.0,0.07}},0.4,0.5,0.125},{0.4,0.9,26,0,{{0.0,0.07},{0.6,0.085},{1.0,0.045}},0.55,0.95,0.015}},
        std::vector<FinSeg>{{0.45,0.52,3,1,{{0.0,0.03},{1.0,0.06}},0.4,0.5,0.1},{0.52,0.9,24,0,{{0.0,0.07},{0.6,0.08},{1.0,0.045}},0.55,0.95,0.015}},
        {0.3, 0.0, 0.15, 0.03, 16, 1, 0.45}, // pectoral
        {true, 0.3, 0.07, 5}, // pelvic
        {1, 0.2, 0.19, 0.55, 16}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        2767480, 0.1, 0.05
    },
    { /* sergeant */
        5, 0.79, 2.1, // pattern, body, sec
        {{0.0,0.005},{0.03,0.032},{0.08,0.075},{0.16,0.13},{0.28,0.175},{0.42,0.19},{0.56,0.176},{0.7,0.138},{0.84,0.085},{1.0,0.055}},
        {{0.0,0.005},{0.03,0.026},{0.08,0.06},{0.16,0.103},{0.28,0.143},{0.42,0.155},{0.56,0.143},{0.7,0.113},{0.84,0.073},{1.0,0.05}},
        {{0.0,0.005},{0.05,0.03},{0.15,0.05},{0.3,0.057},{0.5,0.052},{0.7,0.04},{0.9,0.024},{1.0,0.02}},
        {0.06, -0.004, 0.0, 0.0}, // mouth
        {0.15, 0.055, 0.03}, // eye
        0.28, 0.026, 0.55, 0.6, 0.15, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.3,0.6,13,1,{{0.0,0.05},{0.3,0.07},{1.0,0.065}},0.35,0.5,0.16},{0.6,0.86,13,0,{{0.0,0.075},{0.5,0.08},{1.0,0.035}},0.6,1.0,0.015}},
        std::vector<FinSeg>{{0.56,0.62,2,1,{{0.0,0.04},{1.0,0.06}},0.4,0.5,0.1},{0.62,0.85,12,0,{{0.0,0.075},{0.5,0.078},{1.0,0.035}},0.6,1.0,0.015}},
        {0.3, -0.01, 0.16, 0.035, 18, 0, 0.45}, // pectoral
        {true, 0.33, 0.11, 6}, // pelvic
        {0, 0.21, 0.17, 0.6, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        12628064, 0.1, 0.15
    },
    { /* wrasse */
        6, 0.84, 2.0, // pattern, body, sec
        {{0.0,0.004},{0.03,0.02},{0.08,0.042},{0.18,0.07},{0.32,0.088},{0.5,0.09},{0.68,0.075},{0.85,0.05},{1.0,0.042}},
        {{0.0,0.004},{0.03,0.018},{0.08,0.038},{0.18,0.063},{0.32,0.08},{0.5,0.082},{0.68,0.068},{0.85,0.046},{1.0,0.04}},
        {{0.0,0.004},{0.05,0.022},{0.15,0.038},{0.3,0.045},{0.5,0.043},{0.7,0.034},{0.9,0.022},{1.0,0.018}},
        {0.07, -0.004, 0.0, 0.0}, // mouth
        {0.13, 0.03, 0.02}, // eye
        0.25, 0.02, 0.35, 0.55, 0.25, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.28,0.5,8,1,{{0.0,0.03},{1.0,0.035}},0.5,0.6,0.075},{0.5,0.85,13,0,{{0.0,0.038},{1.0,0.03}},0.6,0.8,0.015}},
        std::vector<FinSeg>{{0.56,0.84,14,0,{{0.0,0.03},{1.0,0.028}},0.6,0.8,0.015}},
        {0.24, 0.0, 0.12, 0.024, 13, 0, 0.5}, // pectoral
        {true, 0.28, 0.06, 5}, // pelvic
        {3, 0.16, 0.1, 0.88, 13}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13658688, 0.15, 0.1
    },
    { /* parrot */
        7, 0.82, 2.2, // pattern, body, sec
        {{0.0,0.012},{0.02,0.035},{0.06,0.068},{0.12,0.098},{0.22,0.128},{0.36,0.143},{0.5,0.14},{0.64,0.118},{0.78,0.088},{0.9,0.066},{1.0,0.058}},
        {{0.0,0.012},{0.02,0.03},{0.06,0.055},{0.12,0.083},{0.22,0.108},{0.36,0.123},{0.5,0.12},{0.64,0.103},{0.78,0.078},{0.9,0.06},{1.0,0.055}},
        {{0.0,0.01},{0.04,0.038},{0.12,0.062},{0.25,0.077},{0.45,0.075},{0.65,0.06},{0.85,0.04},{1.0,0.029}},
        {0.06, -0.018, -0.012, 0.0}, // mouth
        {0.13, 0.052, 0.018}, // eye
        0.27, 0.034, 0.75, 0.55, 0.3, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.28,0.55,9,1,{{0.0,0.035},{1.0,0.04}},0.5,0.6,0.075},{0.55,0.84,10,0,{{0.0,0.045},{1.0,0.035}},0.6,0.8,0.015}},
        std::vector<FinSeg>{{0.6,0.64,2,1,{{0.0,0.025},{1.0,0.035}},0.5,0.6,0.075},{0.64,0.83,9,0,{{0.0,0.04},{1.0,0.032}},0.6,0.8,0.015}},
        {0.26, 0.0, 0.13, 0.03, 13, 0, 0.5}, // pectoral
        {true, 0.3, 0.07, 5}, // pelvic
        {1, 0.18, 0.14, 0.62, 15}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13668400, 0.1, 0.05
    },
    { /* angel */
        8, 0.82, 2.0, // pattern, body, sec
        {{0.0,0.006},{0.03,0.045},{0.08,0.11},{0.16,0.18},{0.28,0.24},{0.42,0.262},{0.56,0.25},{0.7,0.205},{0.84,0.13},{1.0,0.06}},
        {{0.0,0.006},{0.03,0.04},{0.08,0.1},{0.16,0.165},{0.28,0.225},{0.42,0.25},{0.56,0.24},{0.7,0.198},{0.84,0.125},{1.0,0.058}},
        {{0.0,0.005},{0.05,0.025},{0.15,0.04},{0.3,0.046},{0.5,0.043},{0.7,0.034},{0.9,0.02},{1.0,0.016}},
        {0.05, 0.004, 0.006, 0.0}, // mouth
        {0.18, 0.075, 0.026}, // eye
        0.3, 0.03, 0.9, 0.7, 0.1, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.34,0.5,9,1,{{0.0,0.035},{1.0,0.07}},0.4,0.55,0.1},{0.5,0.95,20,0,{{0.0,0.09},{0.7,0.16},{0.85,0.2},{1.0,0.06}},0.7,1.2,0.015}},
        std::vector<FinSeg>{{0.5,0.58,3,1,{{0.0,0.03},{1.0,0.06}},0.4,0.55,0.1},{0.58,0.95,18,0,{{0.0,0.09},{0.7,0.15},{0.85,0.19},{1.0,0.06}},0.7,1.2,0.015}},
        {0.33, 0.0, 0.15, 0.035, 18, 0, 0.4}, // pectoral
        {true, 0.32, 0.14, 6}, // pelvic
        {2, 0.18, 0.14, 1.0, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13672480, 0.05, 0.05
    },
    { /* barracuda */
        9, 0.87, 2.0, // pattern, body, sec
        {{0.0,0.002},{0.03,0.012},{0.08,0.025},{0.16,0.041},{0.28,0.057},{0.42,0.064},{0.58,0.063},{0.72,0.054},{0.85,0.04},{0.95,0.03},{1.0,0.028}},
        {{0.0,0.002},{0.03,0.014},{0.08,0.028},{0.16,0.044},{0.28,0.057},{0.42,0.063},{0.58,0.061},{0.72,0.051},{0.85,0.038},{0.95,0.028},{1.0,0.026}},
        {{0.0,0.002},{0.04,0.014},{0.12,0.028},{0.25,0.039},{0.45,0.044},{0.65,0.039},{0.85,0.028},{1.0,0.018}},
        {0.14, -0.006, -0.002, 0.012}, // mouth
        {0.12, 0.018, 0.012}, // eye
        0.24, 0.008, 0.25, 0.2, 0.05, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.44,0.5,5,1,{{0.0,0.055},{1.0,0.03}},0.35,0.6,0.1},{0.74,0.8,9,0,{{0.0,0.05},{1.0,0.02}},0.55,0.9,0.015}},
        std::vector<FinSeg>{{0.75,0.81,9,0,{{0.0,0.045},{1.0,0.02}},0.55,0.9,0.015}},
        {0.3, -0.015, 0.08, 0.016, 12, 1, 0.35}, // pectoral
        {true, 0.47, 0.05, 6}, // pelvic
        {0, 0.13, 0.1, 0.55, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        12107952, 0.5, 0.55
    },
    { /* redSnapper */
        10, 0.82, 2.15, // pattern, body, sec
        {{0.0,0.004},{0.02,0.02},{0.06,0.045},{0.12,0.075},{0.2,0.11},{0.3,0.145},{0.42,0.162},{0.55,0.155},{0.68,0.125},{0.8,0.09},{0.9,0.062},{1.0,0.05}},
        {{0.0,0.004},{0.02,0.018},{0.06,0.035},{0.12,0.06},{0.2,0.09},{0.3,0.115},{0.42,0.132},{0.55,0.128},{0.68,0.1},{0.8,0.07},{0.9,0.054},{1.0,0.048}},
        {{0.0,0.004},{0.03,0.02},{0.1,0.042},{0.2,0.058},{0.35,0.066},{0.5,0.062},{0.65,0.05},{0.8,0.034},{0.92,0.024},{1.0,0.02}},
        {0.11, -0.012, -0.004, 0.004}, // mouth
        {0.135, 0.058, 0.022}, // eye
        0.29, 0.018, 0.7, 0.45, 0.15, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.34,0.62,10,1,{{0.0,0.045},{0.3,0.085},{1.0,0.065}},0.3,0.5,0.175},{0.62,0.86,14,0,{{0.0,0.075},{0.4,0.078},{1.0,0.035}},0.6,0.95,0.015}},
        std::vector<FinSeg>{{0.64,0.68,3,1,{{0.0,0.03},{1.0,0.05}},0.4,0.5,0.1},{0.68,0.84,8,0,{{0.0,0.075},{1.0,0.035}},0.6,0.9,0.015}},
        {0.34, -0.02, 0.19, 0.034, 16, 1, 0.35}, // pectoral
        {true, 0.38, 0.11, 6}, // pelvic
        {0, 0.18, 0.13, 0.78, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13119520, 0.3, 0.25
    },
    { /* grouper */
        11, 0.84, 2.2, // pattern, body, sec
        {{0.0,0.006},{0.03,0.03},{0.08,0.06},{0.15,0.094},{0.25,0.128},{0.38,0.148},{0.52,0.146},{0.66,0.126},{0.8,0.094},{0.92,0.07},{1.0,0.06}},
        {{0.0,0.006},{0.03,0.03},{0.08,0.06},{0.15,0.09},{0.25,0.12},{0.38,0.137},{0.52,0.134},{0.66,0.11},{0.8,0.08},{0.92,0.063},{1.0,0.058}},
        {{0.0,0.006},{0.04,0.035},{0.12,0.064},{0.25,0.079},{0.4,0.081},{0.6,0.07},{0.8,0.05},{1.0,0.03}},
        {0.16, -0.022, -0.01, 0.008}, // mouth
        {0.14, 0.07, 0.019}, // eye
        0.33, 0.011, 0.4, 0.55, 0.2, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.3,0.6,11,1,{{0.0,0.04},{0.3,0.07},{1.0,0.055}},0.3,0.45,0.21},{0.6,0.85,17,0,{{0.0,0.065},{0.5,0.075},{1.0,0.03}},0.55,0.9,0.015}},
        std::vector<FinSeg>{{0.64,0.68,3,1,{{0.0,0.025},{1.0,0.04}},0.4,0.5,0.125},{0.68,0.84,8,0,{{0.0,0.065},{0.5,0.07},{1.0,0.035}},0.55,0.9,0.015}},
        {0.33, -0.02, 0.16, 0.04, 17, 0, 0.4}, // pectoral
        {true, 0.35, 0.12, 6}, // pelvic
        {2, 0.16, 0.11, 1.0, 15}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        10127968, 0.05, 0.0
    },
    { /* tuna */
        12, 0.84, 2.0, // pattern, body, sec
        {{0.0,0.003},{0.03,0.02},{0.08,0.045},{0.15,0.075},{0.26,0.105},{0.38,0.118},{0.5,0.115},{0.62,0.095},{0.74,0.065},{0.86,0.035},{0.95,0.02},{1.0,0.018}},
        {{0.0,0.003},{0.03,0.018},{0.08,0.04},{0.15,0.065},{0.26,0.092},{0.38,0.105},{0.5,0.102},{0.62,0.085},{0.74,0.058},{0.86,0.032},{0.95,0.018},{1.0,0.016}},
        {{0.0,0.003},{0.04,0.025},{0.12,0.055},{0.25,0.08},{0.4,0.088},{0.55,0.08},{0.7,0.058},{0.85,0.035},{0.95,0.03},{1.0,0.02}},
        {0.085, -0.008, -0.003, 0.003}, // mouth
        {0.1, 0.03, 0.022}, // eye
        0.26, 0.0, 0.0, 0.3, 0.2, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.3,0.47,13,1,{{0.0,0.07},{0.3,0.06},{1.0,0.015}},0.45,0.8,0.1},{0.52,0.6,12,0,{{0.0,0.1},{0.5,0.05},{1.0,0.015}},0.75,1.1,0.015}},
        std::vector<FinSeg>{{0.56,0.63,12,0,{{0.0,0.09},{0.5,0.045},{1.0,0.012}},0.75,1.1,0.015}},
        {0.3, 0.0, 0.2, 0.03, 12, 2, 0.3}, // pectoral
        {true, 0.32, 0.06, 5}, // pelvic
        {1, 0.16, 0.25, 0.25, 19}, // caudal
        {true, 0.64, 0.95, 8, 7}, // finlets
        12623936, 0.9, 0.55
    },
    { /* mahi */
        13, 0.83, 2.0, // pattern, body, sec
        {{0.0,0.016},{0.005,0.075},{0.013,0.12},{0.03,0.148},{0.07,0.16},{0.18,0.154},{0.32,0.134},{0.48,0.112},{0.64,0.088},{0.8,0.06},{0.92,0.036},{1.0,0.026}},
        {{0.0,0.01},{0.03,0.045},{0.08,0.072},{0.15,0.09},{0.3,0.096},{0.45,0.09},{0.6,0.078},{0.75,0.06},{0.9,0.035},{1.0,0.022}},
        {{0.0,0.008},{0.04,0.034},{0.15,0.05},{0.3,0.052},{0.5,0.045},{0.7,0.035},{0.9,0.02},{1.0,0.015}},
        {0.075, -0.03, -0.02, 0.004}, // mouth
        {0.085, 0.012, 0.017}, // eye
        0.22, 0.007, 0.2, 0.25, 0.25, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.07,0.97,44,0,{{0.0,0.075},{0.08,0.105},{0.3,0.08},{0.8,0.055},{1.0,0.03}},0.35,0.9,0.015}},
        std::vector<FinSeg>{{0.5,0.97,24,0,{{0.0,0.055},{0.2,0.06},{1.0,0.03}},0.5,0.9,0.015}},
        {0.2, -0.02, 0.11, 0.022, 16, 1, 0.4}, // pectoral
        {true, 0.22, 0.08, 6}, // pelvic
        {0, 0.17, 0.17, 0.3, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        9079376, 0.6, 0.25
    },
    { /* mullet */
        14, 0.82, 2.15, // pattern, body, sec
        {{0.0,0.008},{0.03,0.03},{0.08,0.055},{0.16,0.08},{0.28,0.1},{0.42,0.107},{0.56,0.1},{0.7,0.082},{0.84,0.058},{1.0,0.044}},
        {{0.0,0.008},{0.03,0.028},{0.08,0.05},{0.16,0.072},{0.28,0.088},{0.42,0.093},{0.56,0.086},{0.7,0.07},{0.84,0.05},{1.0,0.04}},
        {{0.0,0.008},{0.04,0.036},{0.12,0.06},{0.25,0.072},{0.42,0.072},{0.6,0.06},{0.8,0.04},{1.0,0.024}},
        {0.055, -0.004, 0.0, 0.0}, // mouth
        {0.1, 0.024, 0.02}, // eye
        0.25, 0.024, 0.6, 0.3, 0.0, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.44,0.52,4,1,{{0.0,0.06},{1.0,0.035}},0.35,0.6,0.125},{0.66,0.74,9,0,{{0.0,0.06},{1.0,0.025}},0.55,0.9,0.015}},
        std::vector<FinSeg>{{0.62,0.72,11,0,{{0.0,0.055},{1.0,0.025}},0.55,0.9,0.015}},
        {0.27, 0.03, 0.13, 0.022, 16, 1, 0.45}, // pectoral
        {true, 0.4, 0.08, 6}, // pelvic
        {0, 0.18, 0.13, 0.6, 15}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13154448, 0.5, 0.55
    },
    { /* needlefish */
        15, 0.9, 2.0, // pattern, body, sec
        {{0.0,0.0015},{0.1,0.0035},{0.17,0.007},{0.22,0.017},{0.28,0.026},{0.4,0.032},{0.6,0.034},{0.78,0.03},{0.9,0.02},{1.0,0.014}},
        {{0.0,0.0015},{0.1,0.0035},{0.17,0.007},{0.22,0.016},{0.28,0.024},{0.4,0.03},{0.6,0.032},{0.78,0.028},{0.9,0.019},{1.0,0.013}},
        {{0.0,0.0015},{0.1,0.003},{0.18,0.008},{0.24,0.02},{0.4,0.026},{0.7,0.024},{0.9,0.016},{1.0,0.012}},
        {0.2, 0.0, 0.0, 0.006}, // mouth
        {0.235, 0.008, 0.012}, // eye
        0.3, 0.0, 0.0, -0.7, 0.0, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.76,0.9,14,0,{{0.0,0.04},{0.2,0.035},{1.0,0.018}},0.6,0.95,0.015}},
        std::vector<FinSeg>{{0.73,0.89,18,0,{{0.0,0.04},{0.2,0.035},{1.0,0.018}},0.6,0.95,0.015}},
        {0.33, 0.006, 0.06, 0.01, 12, 1, 0.35}, // pectoral
        {true, 0.62, 0.04, 6}, // pelvic
        {0, 0.1, 0.06, 0.75, 15}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13686984, 0.6, 0.55
    },
    { /* jack */
        16, 0.78, 2.0, // pattern, body, sec
        {{0.0,0.004},{0.03,0.024},{0.08,0.055},{0.16,0.088},{0.28,0.114},{0.42,0.12},{0.56,0.107},{0.7,0.078},{0.84,0.042},{0.94,0.024},{1.0,0.02}},
        {{0.0,0.004},{0.03,0.02},{0.08,0.046},{0.16,0.074},{0.28,0.098},{0.42,0.105},{0.56,0.094},{0.7,0.068},{0.84,0.037},{0.94,0.022},{1.0,0.019}},
        {{0.0,0.004},{0.05,0.022},{0.15,0.04},{0.3,0.048},{0.5,0.044},{0.7,0.032},{0.88,0.02},{1.0,0.016}},
        {0.09, -0.006, -0.002, 0.002}, // mouth
        {0.12, 0.03, 0.024}, // eye
        0.26, 0.008, 0.2, 0.35, 0.45, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.34,0.46,8,1,{{0.0,0.045},{0.3,0.05},{1.0,0.02}},0.4,0.7,0.15},{0.47,0.84,27,0,{{0.0,0.075},{0.15,0.06},{1.0,0.025}},0.55,1.05,0.015}},
        std::vector<FinSeg>{{0.54,0.57,2,1,{{0.0,0.02},{1.0,0.03}},0.5,0.6,0.15},{0.58,0.84,24,0,{{0.0,0.065},{0.15,0.05},{1.0,0.022}},0.55,1.05,0.015}},
        {0.29, 0.0, 0.2, 0.024, 19, 2, 0.35}, // pectoral
        {true, 0.31, 0.07, 6}, // pelvic
        {0, 0.22, 0.19, 0.25, 17}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        13156512, 0.7, 0.5
    },
    { /* tarpon */
        17, 0.8, 2.05, // pattern, body, sec
        {{0.0,0.004},{0.03,0.02},{0.08,0.045},{0.16,0.075},{0.28,0.1},{0.42,0.11},{0.56,0.102},{0.7,0.08},{0.84,0.052},{1.0,0.036}},
        {{0.0,0.004},{0.03,0.022},{0.08,0.05},{0.16,0.078},{0.28,0.098},{0.42,0.105},{0.56,0.098},{0.7,0.077},{0.84,0.05},{1.0,0.034}},
        {{0.0,0.004},{0.05,0.025},{0.15,0.044},{0.3,0.052},{0.5,0.05},{0.7,0.04},{0.88,0.026},{1.0,0.018}},
        {0.13, 0.004, 0.018, 0.014}, // mouth
        {0.09, 0.028, 0.022}, // eye
        0.22, 0.05, 1.0, 0.05, 0.05, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{{0.45,0.56,13,0,{{0.0,0.07},{0.6,0.06},{0.93,0.05},{1.0,0.2}},0.45,0.95,0.015}},
        std::vector<FinSeg>{{0.64,0.78,20,0,{{0.0,0.07},{0.3,0.05},{1.0,0.02}},0.5,0.95,0.015}},
        {0.24, -0.06, 0.13, 0.02, 13, 1, 0.5}, // pectoral
        {true, 0.43, 0.08, 9}, // pelvic
        {0, 0.2, 0.17, 0.35, 19}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        12632240, 0.3, 0.8
    },
    { /* stingray */
        18, 1.0, 2.0, // pattern, body, sec
        {}, {}, {},
        {0.1, -0.03, -0.03, 0.0}, // mouth
        {0.3, 0.05, 0.012}, // eye
        0.4, 0.0, 0.0, 0.0, 0.0, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{},
        std::vector<FinSeg>{},
        {0.0, 0.0, 0.0, 0.0, 0, 0, 0.0}, // pectoral
        {false, 0.0, 0.0, 0}, // pelvic
        {0, 0.0, 0.0, 0.0, 0}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        6316096, 0.0, 0.0
    },
    { /* eagleRay */
        19, 1.0, 2.0, // pattern, body, sec
        {}, {}, {},
        {0.1, -0.03, -0.03, 0.0}, // mouth
        {0.2, 0.05, 0.014}, // eye
        0.3, 0.0, 0.0, 0.0, 0.0, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{},
        std::vector<FinSeg>{},
        {0.0, 0.0, 0.0, 0.0, 0, 0, 0.0}, // pectoral
        {false, 0.0, 0.0, 0}, // pelvic
        {0, 0.0, 0.0, 0.0, 0}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        4210752, 0.0, 0.0
    },
    { /* turtle */
        20, 1.0, 2.0, // pattern, body, sec
        {}, {}, {},
        {0.05, 0.0, 0.0, 0.0}, // mouth
        {0.1, 0.04, 0.013}, // eye
        0.2, 0.0, 0.0, 0.0, 0.0, // opercle scales scaleVis lateral arch
        std::vector<FinSeg>{},
        std::vector<FinSeg>{},
        {0.0, 0.0, 0.0, 0.0, 0, 0, 0.0}, // pectoral
        {false, 0.0, 0.0, 0}, // pelvic
        {0, 0.0, 0.0, 0.0, 0}, // caudal
        {false, 0.0, 0.0, 0, 0}, // finlets
        3153936, 0.0, 0.0
    },
};

static const SkinDef SKIN_TABLE[SP_COUNT] = {
    /* silverside  */ { 0x6d8a7au, 0xc4ccceu, 0xe6eaeau, 0xa8b4aeu, 0x98a4a0u, 0.3 },
    /* chromis     */ { 0x173a78u, 0x2764b8u, 0x5588c4u, 0x2d62b0u, 0x0c1424u, 0.4 },
    /* grunt       */ { 0xa88a2cu, 0xdcbc3au, 0xe6ddb0u, 0xd8ac30u, 0xc89a24u, 0.4 },
    /* yellowtail  */ { 0x566a92u, 0x9ea6beu, 0xefe6e4u, 0xdcc676u, 0xe2c040u, 0.35 },
    /* tang        */ { 0x12296cu, 0x2242a0u, 0x2a4aa8u, 0x243f96u, 0x6aa2dcu, 0.45 },
    /* sergeant    */ { 0xc4ac3cu, 0xc6cabcu, 0xe6e6dcu, 0xaaaa98u, 0x8a8a80u, 0.4 },
    /* wrasse      */ { 0xd4bc1eu, 0xe4cc3cu, 0xeeeed4u, 0xdcca96u, 0xc8b070u, 0.4 },
    /* parrot      */ { 0x1d6a4cu, 0x2e9a7au, 0x6cbc9cu, 0x3c9a7au, 0xcc7a5au, 0.4 },
    /* angel       */ { 0x0e0e12u, 0x121216u, 0x16161au, 0x0e0e12u, 0x2c2410u, 0.45 },
    /* barracuda   */ { 0x36464cu, 0xb4bcc0u, 0xe6eaecu, 0x5a6464u, 0x2c3434u, 0.3 },
    /* redSnapper  */ { 0xb83a3cu, 0xd86a6au, 0xeeccc4u, 0xcc3c34u, 0xb82c24u, 0.33 },
    /* grouper     */ { 0x7a6248u, 0xb49c7cu, 0xd8ccb4u, 0x6e5a40u, 0x3c3024u, 0.4 },
    /* tuna        */ { 0x0e1628u, 0x66748au, 0xd6dadeu, 0x1e2630u, 0x161a22u, 0.28 },
    /* mahi        */ { 0x125c6au, 0xcdb52au, 0xefe29au, 0x2c5c9cu, 0x1c4c9cu, 0.3 },
    /* mullet      */ { 0x485856u, 0xb4bcbeu, 0xe6eaeau, 0x848c8cu, 0x6c7474u, 0.33 },
    /* needlefish  */ { 0x36766cu, 0xb4ccccu, 0xeef2f2u, 0x76968eu, 0x46666cu, 0.3 },
    /* jack        */ { 0x56768cu, 0xbcc8d0u, 0xe6eceeu, 0x86949cu, 0x3c444cu, 0.3 },
    /* tarpon      */ { 0x364c5cu, 0xd4dadcu, 0xeef0f2u, 0x86949cu, 0x4c565cu, 0.28 },
    /* stingray    */ { 0x6c604cu, 0x7a6c56u, 0xd8d6d0u, 0x4c4236u, 0x8a7c66u, 0.5 },
    /* eagleRay    */ { 0x14181eu, 0x1c2028u, 0xe0e2e2u, 0x101418u, 0x2a2e36u, 0.35 },
    /* turtle      */ { 0x3e3220u, 0x86683au, 0xc8b884u, 0x4a4238u, 0x9a9280u, 0.45 },
};
    // sRGB hex -> linear-sRGB Color components, exactly as the reference's Color.setHex:
    // byte / 255 through SRGBToLinear (the reference runs three with ColorManagement enabled).
    inline double srgbToLinear( double c )
    {
        return c < 0.04045 ? c * 0.0773993808 : std::pow( c * 0.9478672986 + 0.0521327014, 2.4 );
    }
    inline void hexToRgb( unsigned int hex, double out[3] )
    {
        out[0] = srgbToLinear( (double)( ( hex >> 16 ) & 255u ) / 255.0 );
        out[1] = srgbToLinear( (double)( ( hex >> 8 ) & 255u ) / 255.0 );
        out[2] = srgbToLinear( (double)( hex & 255u ) / 255.0 );
    }

    inline const SpeciesDef& speciesByName( const std::string& name )
    {
        for ( int i = 0; i < SP_COUNT; ++i )
            if ( name == SPECIES_NAMES[ i ] ) return SPECIES_TABLE[ i ];
        return SPECIES_TABLE[ 0 ];
    }
    inline int speciesIndexByName( const std::string& name )
    {
        for ( int i = 0; i < SP_COUNT; ++i )
            if ( name == SPECIES_NAMES[ i ] ) return i;
        return -1;
    }

    // ------------------------------------------------------------------------- helpers
    inline int signD( double x ) { return ( x > 0 ) - ( x < 0 ); }
    // Math.hypot's two / three argument forms (V8 scales by the largest component)
    inline double hypot2( double x, double y ) { return std::hypot( x, y ); }
    inline double hypot3( double x, double y, double z ) { return std::hypot( x, y, z ); }

    // ------------------------------------------------------------------------- mesh accumulator
    // MeshData of FishGeometry.js: doubles while building, Float32Array when 'built'.
    struct MeshData
    {
        std::vector<double> pos, dat;
        std::vector<int> idx;
        std::vector<std::pair<int, int>> seams;

        int v( double x, double y, double z, double d0, double d1, double d2, double d3 )
        {
            pos.push_back( x ); pos.push_back( y ); pos.push_back( z );
            dat.push_back( d0 ); dat.push_back( d1 ); dat.push_back( d2 ); dat.push_back( d3 );
            return (int)( pos.size() / 3 ) - 1;
        }
        void tri( int a, int b, int c ) { idx.push_back( a ); idx.push_back( b ); idx.push_back( c ); }
        // a b / d c, counter-clockwise seen from the front
        void quad( int a, int b, int c, int d )
        {
            idx.push_back( a ); idx.push_back( b ); idx.push_back( d );
            idx.push_back( b ); idx.push_back( c ); idx.push_back( d );
        }
        int nv() const { return (int)( pos.size() / 3 ); }
        int ni() const { return (int)idx.size(); }
    };

    // The built geometry of one model kind (what the reference's BufferGeometry holds): positions,
    // aData and normals are Float32Array, indices Uint32Array.
    struct Geo
    {
        std::vector<float> pos, dat, nrm;
        std::vector<uint32_t> idx;
        int nv() const { return (int)( pos.size() / 3 ); }
        int ni() const { return (int)idx.size(); }
        std::vector<float> verts;   // exported 13-float records
        std::vector<uint32_t> ind;  // exported index buffer
    };

    // =====================================================================================
    // FishGeometry.js -- procedural fish meshes from the anatomy tables
    inline double prof( const std::vector<P2>& pts, double u )
    {
        if ( u <= pts[ 0 ].u ) return pts[ 0 ].v;
        for ( size_t i = 1; i < pts.size(); ++i )
        {
            if ( u <= pts[ i ].u )
            {
                const P2& a = pts[ i - 1 ]; const P2& b = pts[ i ];
                const double t = ( u - a.u ) / ( b.u - a.u );
                const double s = t * t * ( 3 - 2 * t );
                return a.v + ( b.v - a.v ) * ( 0.5 * t + 0.5 * s );
            }
        }
        return pts[ pts.size() - 1 ].v;
    }

    struct Section { double T, B, W, e; };
    inline Section section( const SpeciesDef& S, double u )
    {
        Section c;
        c.T = prof( S.top, u ); c.B = prof( S.bot, u ); c.W = prof( S.wid, u );
        c.e = 2.0 / S.sec;
        return c;
    }

    // point on the section outline at angle phi (0 top, PI/2 right flank (+x), PI belly)
    inline void outline( const Section& c, double phi, double out[2] )
    {
        const double s = std::sin( phi ), k = std::cos( phi );
        out[ 0 ] = c.W * signD( s ) * std::pow( std::abs( s ), c.e );
        out[ 1 ] = ( k >= 0 ? c.T : c.B ) * signD( k ) * std::pow( std::abs( k ), c.e );
    }

    // arc length along the outline from the dorsal midline to angle phi (0 .. PI)
    inline double arcTo( const Section& c, double phi )
    {
        const int n = 24;
        double p[2], q[2];
        outline( c, 0, p );
        double s = 0;
        for ( int i = 1; i <= n; ++i )
        {
            outline( c, phi * i / n, q );
            s += hypot2( q[ 0 ] - p[ 0 ], q[ 1 ] - p[ 1 ] );
            p[ 0 ] = q[ 0 ]; p[ 1 ] = q[ 1 ];
        }
        return s;
    }

    // half width of the body surface at height y on the section (0 outside)
    inline double surfaceX( const Section& c, double y )
    {
        const double H = y >= 0 ? c.T : c.B;
        const double r = std::min( 1.0, std::abs( y ) / std::max( H, 1e-4 ) );
        const double n = 2.0 / c.e;
        return c.W * std::pow( std::max( 0.0, 1 - std::pow( r, n ) ), 1.0 / n );
    }

    // angle on the outline where it crosses height y on the right flank
    inline double angleAt( const Section& c, double y )
    {
        const double e = c.e;
        const double k = y >= 0
            ? std::pow( clampD( y / std::max( c.T, 1e-4 ), 0, 0.97 ), 1.0 / e )
            : -std::pow( clampD( -y / std::max( c.B, 1e-4 ), 0, 0.97 ), 1.0 / e );
        return std::acos( k );
    }

    inline std::vector<double> ringUs( const SpeciesDef& S, int lod, double u0, double u1 )
    {
        const int n = ( lod == 0 ) ? 34 : ( lod == 1 ) ? 16 : ( lod == 2 ) ? 7 : 4;
        std::vector<double> us;
        for ( int i = 0; i <= n; ++i )
        {
            const double t = (double)i / n;
            us.push_back( 0.6 * std::pow( t, 1.55 ) + 0.4 * t ); // denser at the head
        }
        us[ 0 ] = ( lod == 0 ) ? 0.006 : ( lod == 1 ) ? 0.014 : ( lod == 2 ) ? 0.03 : 0.05;
        // rings exactly at the corner of the mouth (jaw hinge) and around the eye
        const auto snap = [&us]( double u )
        {
            size_t best = 1; double bd = std::numeric_limits<double>::infinity();
            for ( size_t i = 1; i + 1 < us.size(); ++i )
            {
                const double d = std::abs( us[ i ] - u );
                if ( d < bd ) { bd = d; best = i; }
            }
            us[ best ] = u;
        };
        if ( lod < 2 ) snap( S.mouth.corner );
        std::vector<double> out;
        for ( double u : us ) if ( u >= u0 - 1e-6 && u <= u1 + 1e-6 ) out.push_back( u );
        if ( out[ 0 ] > u0 + 1e-4 && u0 > 0 ) out.insert( out.begin(), u0 );
        if ( out[ out.size() - 1 ] < u1 - 1e-4 ) out.push_back( u1 );
        return out;
    }

    struct Ring
    {
        double u = 0, z = 0, phiM = 0, wj = 0, jawFwd = 0;
        Section c;
        std::vector<int> upper, lower;
    };

    // cut face: the section filled with flesh (coordinates on the face in z / w)
    inline void fleshCap( MeshData& M, const Ring& ring, int nu, int nl, double L, bool front )
    {
        std::vector<int> ids( ring.upper );
        for ( int j = 1; j < nl; ++j ) ids.push_back( ring.lower[ (size_t)j ] );
        std::vector<int> verts;
        for ( int i : ids )
        {
            const double x = M.pos[ (size_t)i * 3 ], y = M.pos[ (size_t)i * 3 + 1 ];
            verts.push_back( M.v( x, y, ring.z, ring.u * L, P_FLESH, x, y ) );
        }
        const double cy = ( ring.c.T - ring.c.B ) * 0.3;
        const int c = M.v( 0, cy, ring.z, ring.u * L, P_FLESH, 0, cy );
        for ( size_t j = 0; j < verts.size(); ++j )
        {
            const int a = verts[ j ], b = verts[ ( j + 1 ) % verts.size() ];
            if ( front ) M.tri( c, b, a );
            else M.tri( c, a, b );
        }
    }

    // o: { lod, mouth (split jaws + cavity), u0, u1 (cut pieces: flesh caps at the cut ends) }
    inline std::vector<Ring> buildBody( MeshData& M, const SpeciesDef& S, int lod, bool mouth, double u0, double u1 )
    {
        const double L = S.body;
        const auto zOf = [L]( double u ) { return 0.5 - u * L; };
        const int NQ = ( lod == 0 ) ? 26 : ( lod == 1 ) ? 14 : ( lod == 2 ) ? 7 : 5;
        const std::vector<double> us = ringUs( S, lod, u0, u1 );
        mouth = mouth && u0 == 0;
        const auto& Mo = S.mouth;
        const double corner = Mo.corner;
        const auto mouthY = [&Mo, corner]( double u ) { return lerp( Mo.tip, Mo.y, std::min( 1.0, u / corner ) ); };
        // angle of the upper / lower split: the mouth line up to the corner, then kept
        const Section cCorner = section( S, corner );
        const double phiCorner = angleAt( cCorner, Mo.y );
        // the reference's clamp is Math.max(a, Math.min(b, x)); at lod 3 (NQ = 5) the two bounds
        // are inverted (3, 2) and the JavaScript result is 3, not 2 -- kept exactly
        const int nu = (int)std::max( 3.0, std::min( (double)( NQ - 3 ), jsRound( NQ * phiCorner / PI ) ) ), nl = NQ - nu;
        const auto jawW = [&]( double u ) { return mouth ? 1.0 - smoothstep( corner * 0.8, corner * 1.3, u ) : 0.0; };
        std::vector<Ring> rings;
        double p[ 2 ];

        for ( double u : us )
        {
            const Section c = section( S, u );
            const double phiM = u < corner
                ? angleAt( c, mouthY( u ) )
                : angleAt( c, Mo.y * ( c.T + c.B ) / ( cCorner.T + cCorner.B ) );
            const double z = zOf( u );
            Ring ring;
            ring.u = u; ring.z = z;
            const double wj = jawW( u );
            const double arcHalf = arcTo( c, PI );
            for ( int j = 0; j <= nu; ++j )
            {
                const double phi = -phiM + 2 * phiM * j / nu;
                outline( c, phi, p );
                const double s = arcTo( c, std::abs( phi ) );
                const double h = p[ 1 ] >= 0 ? p[ 1 ] / std::max( c.T, 1e-4 ) : p[ 1 ] / std::max( c.B, 1e-4 );
                ring.upper.push_back( M.v( p[ 0 ], p[ 1 ], z, u * L, P_BODY, s, h ) );
            }
            for ( int j = 0; j <= nl; ++j )
            {
                const double phi = phiM + ( TAU - 2 * phiM ) * j / nl;
                outline( c, phi, p );
                const double a = phi > PI ? TAU - phi : phi;
                const double s = std::min( arcHalf, arcTo( c, a ) );
                const double h = p[ 1 ] >= 0 ? p[ 1 ] / std::max( c.T, 1e-4 ) : p[ 1 ] / std::max( c.B, 1e-4 );
                // lips move with the jaw only in front of the corner (behind it the seam stays closed)
                const double w = ( ( j == 0 || j == nl ) && u >= corner ) ? 0.0 : wj;
                ring.lower.push_back( M.v( p[ 0 ], p[ 1 ], z, u * L, P_BODY + 0.9 * w, s, h ) );
            }
            M.seams.push_back( std::make_pair( ring.upper[ (size_t)nu ], ring.lower[ 0 ] ) );
            M.seams.push_back( std::make_pair( ring.upper[ 0 ], ring.lower[ (size_t)nl ] ) );
            ring.c = c;
            ring.phiM = phiM; ring.wj = wj; ring.jawFwd = 0;
            rings.push_back( ring );
        }

        // skin between the rings
        for ( size_t i = 0; i + 1 < rings.size(); ++i )
        {
            const Ring& A = rings[ i ]; const Ring& B = rings[ i + 1 ];
            for ( int j = 0; j < nu; ++j ) M.quad( A.upper[ (size_t)j ], A.upper[ (size_t)j + 1 ], B.upper[ (size_t)j + 1 ], B.upper[ (size_t)j ] );
            for ( int j = 0; j < nl; ++j ) M.quad( A.lower[ (size_t)j ], A.lower[ (size_t)j + 1 ], B.lower[ (size_t)j + 1 ], B.lower[ (size_t)j ] );
        }

        const Ring& first = rings[ 0 ];
        const Ring& last = rings[ rings.size() - 1 ];

        // ---- snout
        if ( u0 == 0 )
        {
            const double zt = 0.5;
            const double yt = mouthY( 0 );
            const double gap = std::min( first.c.T, first.c.B ) * 0.3;
            const int upTip = M.v( 0, yt + gap * 0.5, zt, 0, P_BODY, 0, 0 );
            const int loTip = M.v( 0, yt - gap * 0.5, zt + ( mouth ? Mo.protrude : 0.0 ), 0, P_BODY + 0.9 * ( mouth ? 1.0 : 0.0 ), 0, 0 );
            for ( int j = 0; j < nu; ++j ) M.tri( upTip, first.upper[ (size_t)j + 1 ], first.upper[ (size_t)j ] );
            for ( int j = 0; j < nl; ++j ) M.tri( loTip, first.lower[ (size_t)j + 1 ], first.lower[ (size_t)j ] );
            if ( ! mouth )
            {
                // closed lips at the tip
                M.tri( upTip, first.upper[ 0 ], loTip );
                M.tri( upTip, loTip, first.upper[ (size_t)nu ] );
            }
            if ( mouth )
            {
                // cavity: roof under the upper jaw and floor over the lower jaw, meeting in the
                // throat at the corner of the mouth
                std::vector<std::array<int, 3>> roof, floorV;
                std::vector<const Ring*> ringsM;
                for ( const Ring& r : rings ) if ( r.u <= corner + 1e-6 ) ringsM.push_back( &r );
                const auto dep = [corner]( double u ) { return std::min( 1.0, u / corner ); };
                for ( const Ring* rp : ringsM )
                {
                    const Ring& r = *rp;
                    const double k = 0.45 * ( 1 - dep( r.u ) );
                    const double ym = mouthY( r.u );
                    const int R = r.upper[ (size_t)nu ], Lf = r.upper[ 0 ];
                    const double rx = M.pos[ (size_t)R * 3 ], lx = M.pos[ (size_t)Lf * 3 ];
                    const double yr = M.pos[ (size_t)R * 3 + 1 ];
                    const double top = r.c.T, bot = r.c.B;
                    const double dd = dep( r.u );
                    roof.push_back( {{
                        M.v( rx * 0.97, yr, r.z, r.u * L, P_MOUTH, dd, 0 ),
                        M.v( 0, ym + k * ( top - ym ) * 0.8, r.z - 0.004, r.u * L, P_MOUTH, dd, 0 ),
                        M.v( lx * 0.97, yr, r.z, r.u * L, P_MOUTH, dd, 0 ) }} );
                    const double w = r.wj;
                    const double zf = r.z + r.jawFwd;
                    floorV.push_back( {{
                        M.v( rx * 0.97, yr, zf, r.u * L, P_MOUTH + 0.9 * w, dd, 0 ),
                        M.v( 0, ym - k * ( ym + bot ) * 0.8, zf - 0.004, r.u * L, P_MOUTH + 0.9 * w, dd, 0 ),
                        M.v( lx * 0.97, yr, zf, r.u * L, P_MOUTH + 0.9 * w, dd, 0 ) }} );
                }
                for ( size_t i = 0; i + 1 < roof.size(); ++i )
                {
                    const auto& a = roof[ i ]; const auto& b = roof[ i + 1 ];
                    // roof faces down (into the mouth)
                    M.quad( a[ 0 ], a[ 1 ], b[ 1 ], b[ 0 ] );
                    M.quad( a[ 1 ], a[ 2 ], b[ 2 ], b[ 1 ] );
                    const auto& f = floorV[ i ]; const auto& g = floorV[ i + 1 ];
                    M.quad( f[ 1 ], f[ 0 ], g[ 0 ], g[ 1 ] );
                    M.quad( f[ 2 ], f[ 1 ], g[ 1 ], g[ 2 ] );
                }
                // front of the cavity closed to the lip tips
                const auto& r0 = roof[ 0 ]; const auto& f0 = floorV[ 0 ];
                M.tri( upTip, r0[ 1 ], r0[ 0 ] );
                M.tri( upTip, r0[ 2 ], r0[ 1 ] );
                M.tri( loTip, f0[ 0 ], f0[ 1 ] );
                M.tri( loTip, f0[ 1 ], f0[ 2 ] );
            }
        }
        else fleshCap( M, first, nu, nl, L, true );

        // ---- caudal peduncle end (under the tail fin) or a cut face
        if ( u1 >= 1 )
        {
            const int end = M.v( 0, 0, last.z - 0.004, L, P_BODY, 0, 0 );
            for ( int j = 0; j < nu; ++j ) M.tri( end, last.upper[ (size_t)j ], last.upper[ (size_t)j + 1 ] );
            for ( int j = 0; j < nl; ++j ) M.tri( end, last.lower[ (size_t)j ], last.lower[ (size_t)j + 1 ] );
        }
        else fleshCap( M, last, nu, nl, L, false );

        return rings;
    }

    // -------------------------------------------------------------------------------- fins
    struct Ray { double b[3], t[3], ub, ut; };

    // A membrane between rays; notch: membrane dip between the tips; rows: vertex rows from the
    // base to the edge; rayIds: ray coordinate of each ray.
    inline void membrane( MeshData& M, int part, const std::vector<Ray>& rays, double notch, int rows,
                          const std::vector<double>& rayIds, bool flip )
    {
        struct Col { double b[3], t[3], ub, ut, dip, id; };
        std::vector<Col> cols;
        for ( size_t k = 0; k < rays.size(); ++k )
        {
            Col c; for ( int e = 0; e < 3; ++e ) { c.b[ e ] = rays[ k ].b[ e ]; c.t[ e ] = rays[ k ].t[ e ]; }
            c.ub = rays[ k ].ub; c.ut = rays[ k ].ut; c.dip = 0; c.id = rayIds[ k ];
            cols.push_back( c );
            if ( k + 1 < rays.size() )
            {
                const Ray& a = rays[ k ]; const Ray& b = rays[ k + 1 ];
                const auto mid = []( double p, double q ) { return ( p + q ) / 2.0; };
                Col m;
                for ( int e = 0; e < 3; ++e ) { m.b[ e ] = mid( a.b[ e ], b.b[ e ] ); m.t[ e ] = mid( a.t[ e ], b.t[ e ] ); }
                m.ub = mid( a.ub, b.ub ); m.ut = mid( a.ut, b.ut ); m.dip = notch;
                m.id = mid( rayIds[ k ], rayIds[ k + 1 ] );
                cols.push_back( m );
            }
        }
        // front and back faces (separate vertices: opposite normals)
        for ( int bi = 0; bi < 2; ++bi )
        {
            const bool back = ( bi == 1 );
            std::vector<std::vector<int>> grid;
            for ( const Col& c : cols )
            {
                std::vector<int> col;
                const double top = 1 - c.dip;
                for ( int r = 0; r <= rows; ++r )
                {
                    const double t = ( (double)r / rows ) * top;
                    int id = M.v(
                        lerp( c.b[ 0 ], c.t[ 0 ], t ), lerp( c.b[ 1 ], c.t[ 1 ], t ), lerp( c.b[ 2 ], c.t[ 2 ], t ),
                        lerp( c.ub, c.ut, t ), part, t, c.id );
                    col.push_back( id );
                }
                grid.push_back( col );
            }
            for ( size_t k = 0; k + 1 < grid.size(); ++k )
                for ( int r = 0; r < rows; ++r )
                {
                    const int a = grid[ k ][ (size_t)r ], b = grid[ k + 1 ][ (size_t)r ];
                    const int c = grid[ k + 1 ][ (size_t)r + 1 ], d = grid[ k ][ (size_t)r + 1 ];
                    if ( back != flip ) M.quad( b, a, d, c );
                    else M.quad( a, b, c, d );
                }
        }
    }

    // subset of ray indices for a level of detail (always the first and the last)
    inline std::vector<int> pickRays( int n, int maxRays )
    {
        std::vector<int> out;
        if ( n <= maxRays ) { for ( int i = 0; i < n; ++i ) out.push_back( i ); return out; }
        for ( int i = 0; i < maxRays; ++i ) out.push_back( (int)jsRound( (double)i * ( n - 1 ) / ( maxRays - 1 ) ) );
        return out;
    }

    // dorsal (sign 1) and anal (sign -1) fins along the midline
    inline void midlineFins( MeshData& M, const SpeciesDef& S, const std::vector<FinSeg>& segs, int sign, int lod, bool dead )
    {
        const double L = S.body;
        const auto zOf = [L]( double u ) { return 0.5 - u * L; };
        const int rows = ( lod == 0 ) ? 3 : 1;
        const int maxRays = ( lod == 0 ) ? 40 : ( lod == 1 ) ? 7 : ( lod == 2 ) ? 3 : 2;
        for ( size_t si = 0; si < segs.size(); ++si )
        {
            const FinSeg& seg = segs[ si ];
            const int part = sign > 0 ? ( seg.spiny ? P_DORSAL1 : P_DORSAL2 ) : P_ANAL;
            const std::vector<int> ids = pickRays( seg.rays, maxRays );
            const double fold = dead ? ( seg.spiny ? 0.42 : 0.22 ) : 0.0;
            std::vector<Ray> rays;
            std::vector<double> rayIds;
            for ( int k : ids )
            {
                const double t = seg.rays > 1 ? (double)k / ( seg.rays - 1 ) : 0.0;
                const double u = lerp( seg.from, seg.to, t );
                const Section c = section( S, u );
                const double y0 = sign > 0 ? c.T * 0.9 : -c.B * 0.9;
                double h = prof( seg.h, t ) + ( sign > 0 ? c.T : c.B ) * 0.1;
                double rake = lerp( seg.rake0, seg.rake1, t );
                rake = lerp( rake, 1.45, fold );
                h *= dead ? ( seg.rays > 30 ? 0.85 : 0.95 ) : 1.0;
                Ray r;
                r.b[ 0 ] = 0; r.b[ 1 ] = y0; r.b[ 2 ] = zOf( u );
                r.t[ 0 ] = 0; r.t[ 1 ] = y0 + sign * h * std::cos( rake ); r.t[ 2 ] = zOf( u ) - h * std::sin( rake );
                r.ub = u * L; r.ut = ( u * L ) + h * std::sin( rake );
                rays.push_back( r );
                rayIds.push_back( (double)( k + (int)si * 40 ) );
            }
            membrane( M, part, rays, lod >= 2 ? 0.0 : seg.notch, rows, rayIds, sign < 0 );
        }
    }

    inline void caudalFin( MeshData& M, const SpeciesDef& S, int lod, bool dead )
    {
        const CaudalDef& C = S.caudal;
        const double L = S.body;
        const double zb = 0.5 - L + 0.014;
        const Section cEnd = section( S, 1 );
        const double hp = std::min( cEnd.T, cEnd.B ) * 0.9;
        const int R = C.rays;
        const int maxRays = ( lod == 0 ) ? 40 : ( lod == 1 ) ? 9 : ( lod == 2 ) ? 5 : 3;
        const std::vector<int> ids = pickRays( R, maxRays );
        const double span = C.span * ( dead ? 0.93 : 1.0 );
        std::vector<Ray> rays;
        std::vector<double> rayIds;
        for ( int k : ids )
        {
            const double s = -1.0 + 2.0 * k / ( R - 1 ); // -1 lower lobe .. 1 upper lobe
            const double a = std::abs( s );
            double y, len;
            if ( C.shape == 2 )
            {
                y = span * s * 0.95;
                len = C.len * ( 1 - 0.3 * s * s );
            }
            else if ( C.shape == 3 )
            {
                y = span * s;
                len = C.len * ( 1 - 0.05 * s * s ) * lerp( C.fork, 1.0, a );
            }
            else if ( C.shape == 1 )
            {
                y = span * s * ( 0.75 + 0.25 * a );
                len = C.len * ( C.fork + ( 1 - C.fork ) * std::pow( a, 1.8 ) );
            }
            else
            {
                y = span * s;
                len = C.len * ( C.fork + ( 1 - C.fork ) * std::pow( a, 1.3 ) );
            }
            Ray r;
            r.b[ 0 ] = 0; r.b[ 1 ] = hp * s; r.b[ 2 ] = zb;
            r.t[ 0 ] = 0; r.t[ 1 ] = y; r.t[ 2 ] = zb - 0.014 - len;
            r.ub = L - 0.014; r.ut = L + len;
            rays.push_back( r );
            rayIds.push_back( (double)k );
        }
        membrane( M, P_CAUDAL, rays, lod >= 2 ? 0.0 : 0.05, ( lod == 0 ) ? 3 : 1, rayIds, false );
    }

    // paired fins: rays fanning out from a short base on the flank
    inline void pairedFins( MeshData& M, const SpeciesDef& S, double Fu, double Fy, double Flen, double Fbase,
                            int Frays, int Fshape, double Fspread, int part, int lod, bool dead )
    {
        const double L = S.body;
        const auto zOf = [L]( double u ) { return 0.5 - u * L; };
        const Section c = section( S, Fu );
        const int R = Frays;
        const int maxRays = ( lod == 0 ) ? 24 : ( lod == 1 ) ? 5 : ( lod == 2 ) ? 3 : 2;
        const std::vector<int> ids = pickRays( R, maxRays );
        const int rows = ( lod == 0 ) ? 2 : 1;
        const bool pelvic = ( part == P_PELVIC );
        for ( int si = 0; si < 2; ++si )
        {
            const int side = ( si == 0 ) ? 1 : -1;
            std::vector<Ray> rays;
            std::vector<double> rayIds;
            for ( int k : ids )
            {
                const double t = R > 1 ? (double)k / ( R - 1 ) : 0.0; // 0 leading (upper) ray .. 1 last
                double yb, xb, alpha, len, spread;
                if ( pelvic )
                {
                    yb = -c.B * 0.88;
                    xb = side * ( c.W * 0.22 + t * c.W * 0.12 );
                    alpha = lerp( -0.35, -0.75, t );
                    len = Flen * ( 1 - 0.45 * t );
                    spread = dead ? 0.14 : 0.35;
                }
                else
                {
                    yb = Fy + Fbase * ( 0.5 - t );
                    xb = side * surfaceX( c, yb ) * 0.94;
                    const int shape = Fshape;
                    alpha = shape == 2 ? lerp( 0.05, -0.55, t ) : shape == 1 ? lerp( 0.1, -0.85, t ) : lerp( 0.25, -1.1, t );
                    len = Flen * ( shape == 2 ? 1 - 0.85 * std::pow( t, 0.55 )
                                 : shape == 1 ? 1 - 0.62 * std::pow( t, 0.9 )
                                 : 0.62 + 0.38 * std::sin( PI * ( 0.15 + 0.85 * t ) ) );
                    spread = dead ? 0.16 : Fspread;
                    if ( dead ) alpha = alpha * 0.6 - 0.08; // relaxed: rays closer together, pointing back
                }
                const double dir[3] = { side * std::sin( spread ) * std::cos( alpha ), std::sin( alpha ),
                                        -std::cos( spread ) * std::cos( alpha ) };
                const double zb = zOf( Fu );
                Ray r;
                r.b[ 0 ] = xb; r.b[ 1 ] = yb; r.b[ 2 ] = zb;
                r.t[ 0 ] = xb + dir[ 0 ] * len; r.t[ 1 ] = yb + dir[ 1 ] * len; r.t[ 2 ] = zb + dir[ 2 ] * len;
                r.ub = Fu * L; r.ut = Fu * L - dir[ 2 ] * len;
                rays.push_back( r );
                rayIds.push_back( (double)k );
            }
            const size_t first = M.pos.size() / 3;
            membrane( M, part, rays, lod >= 2 ? 0.0 : 0.035, rows, rayIds, side < 0 );
            // keep the membrane outside the flank it lies against
            for ( size_t i = first; i < M.pos.size() / 3; ++i )
            {
                const double x = M.pos[ i * 3 ], y = M.pos[ i * 3 + 1 ], z = M.pos[ i * 3 + 2 ];
                const double u = clampD( ( 0.5 - z ) / L, 0, 1 );
                const double sx = surfaceX( section( S, u ), y ) + 0.004;
                if ( std::abs( x ) < sx ) M.pos[ i * 3 ] = side * sx;
            }
        }
    }

    inline void finlets( MeshData& M, const SpeciesDef& S, int lod )
    {
        const FinletsDef& F = S.finlets;
        const double L = S.body;
        const auto zOf = [L]( double u ) { return 0.5 - u * L; };
        const int pairs[ 2 ][ 2 ] = { { F.dorsal, 1 }, { F.ventral, -1 } };
        for ( int pi = 0; pi < 2; ++pi )
        {
            const int n = pairs[ pi ][ 0 ], sign = pairs[ pi ][ 1 ];
            for ( int i = 0; i < n; ++i )
            {
                const double u = lerp( F.from, F.to, ( i + 0.5 ) / n );
                const Section c = section( S, u );
                const double y0 = sign > 0 ? c.T * 0.85 : -c.B * 0.85;
                const double w = ( F.to - F.from ) / n * 0.75;
                const double h = 0.006 + ( sign > 0 ? c.T : c.B ) * 0.12;
                for ( int bi = 0; bi < 2; ++bi )
                {
                    const bool back = ( bi == 1 );
                    const int a = M.v( 0, y0, zOf( u ), u * L, P_FINLET, 0, 0 );
                    const int b = M.v( 0, y0, zOf( u + w ), ( u + w ) * L, P_FINLET, 0, 1 );
                    const int t = M.v( 0, y0 + sign * h, zOf( u + w * 1.6 ), ( u + w * 1.6 ) * L, P_FINLET, 1, 0.5 );
                    if ( ( sign > 0 ) != back ) M.tri( a, t, b );
                    else M.tri( a, b, t );
                }
            }
        }
    }

    // domes over the eyes: disc coordinates in z / w
    inline void eyes( MeshData& M, const SpeciesDef& S, int lod )
    {
        const auto& E = S.eye;
        const double L = S.body;
        const double u = E.u, z0 = 0.5 - u * L;
        const Section c = section( S, u );
        const double r = E.r;
        const int segs = lod == 0 ? 18 : 10, ringsN = lod == 0 ? 5 : 2;
        const double bulge = 0.34 * r;
        for ( int si = 0; si < 2; ++si )
        {
            const int side = ( si == 0 ) ? 1 : -1;
            const double xs = surfaceX( c, E.y );
            // axis: sideways, a little forward (fish look ahead) and up
            double ax[3] = { (double)side, 0.06, 0.22 };
            { const double l = hypot3( ax[0], ax[1], ax[2] ); ax[0] /= l; ax[1] /= l; ax[2] /= l; }
            double t1[3] = { 0, 1, 0 };
            t1[0] += ax[0] * ( -ax[1] ); t1[1] += ax[1] * ( -ax[1] ); t1[2] += ax[2] * ( -ax[1] );
            { const double l = hypot3( t1[0], t1[1], t1[2] ); t1[0] /= l; t1[1] /= l; t1[2] /= l; }
            double t2[3];
            t2[0] = ax[1] * t1[2] - ax[2] * t1[1];
            t2[1] = ax[2] * t1[0] - ax[0] * t1[2];
            t2[2] = ax[0] * t1[1] - ax[1] * t1[0];
            const double base[3] = { side * ( xs - r * 0.12 ), E.y, z0 };
            std::vector<std::vector<int>> idx;
            for ( int i = 0; i <= ringsN; ++i )
            {
                const double rho = (double)i / ringsN; // 0 apex .. 1 rim
                std::vector<int> row;
                const int n = i == 0 ? 1 : segs;
                for ( int j = 0; j < n; ++j )
                {
                    const double a = ( (double)j / segs ) * TAU;
                    const double ca = std::cos( a ) * rho, sa = std::sin( a ) * rho;
                    const double h = bulge * ( 1 - rho * rho ) + r * 0.12;
                    const double px = base[ 0 ] + t1[ 0 ] * sa * r + t2[ 0 ] * ca * r + ax[ 0 ] * h;
                    const double py = base[ 1 ] + t1[ 1 ] * sa * r + t2[ 1 ] * ca * r + ax[ 1 ] * h;
                    const double pz = base[ 2 ] + t1[ 2 ] * sa * r + t2[ 2 ] * ca * r + ax[ 2 ] * h;
                    row.push_back( M.v( px, py, pz, u * L, P_EYE, ca * side, sa ) );
                }
                idx.push_back( row );
            }
            for ( int i = 0; i < ringsN; ++i )
                for ( int j = 0; j < segs; ++j )
                {
                    const int j1 = ( j + 1 ) % segs;
                    if ( i == 0 )
                    {
                        if ( side > 0 ) M.tri( idx[ 0 ][ 0 ], idx[ 1 ][ (size_t)j ], idx[ 1 ][ (size_t)j1 ] );
                        else M.tri( idx[ 0 ][ 0 ], idx[ 1 ][ (size_t)j1 ], idx[ 1 ][ (size_t)j ] );
                    }
                    else
                    {
                        const int a = idx[ (size_t)i ][ (size_t)j ], b = idx[ (size_t)i ][ (size_t)j1 ];
                        const int cc = idx[ (size_t)i + 1 ][ (size_t)j1 ], d = idx[ (size_t)i + 1 ][ (size_t)j ];
                        if ( side > 0 ) M.quad( a, d, cc, b );
                        else M.quad( a, b, cc, d );
                    }
                }
        }
    }

    // =====================================================================================
    // CreatureGeometry.js -- the rays (disc + whip tail) and the green sea turtle
    struct Pt5 { double x, y, z, r, sq; };

    // Tapered tube along points (x, y, z, radius, [squash]); part and aData z / w per point.
    inline void tube( MeshData& A, const std::vector<Pt5>& pts, int sides, int part,
                      const std::function<std::array<double, 2>( int, double )>& dataFn, bool caps = true )
    {
        std::vector<std::vector<int>> rows;
        const int n = (int)pts.size();
        for ( int i = 0; i < n; ++i )
        {
            const Pt5& p = pts[ (size_t)i ];
            const Pt5& q = pts[ (size_t)std::min( i + 1, n - 1 ) ];
            const Pt5& o = pts[ (size_t)std::max( i - 1, 0 ) ];
            double d[ 3 ] = { q.x - o.x, q.y - o.y, q.z - o.z };
            { const double l = hypot3( d[ 0 ], d[ 1 ], d[ 2 ] );
              if ( l != 0 ) { d[ 0 ] /= l; d[ 1 ] /= l; d[ 2 ] /= l; } }
            double s1[ 3 ] = { d[ 2 ], 0.0, -d[ 0 ] }; // (0,1,0) x d
            if ( s1[ 0 ] * s1[ 0 ] + s1[ 1 ] * s1[ 1 ] + s1[ 2 ] * s1[ 2 ] < 1e-6 ) { s1[ 0 ] = 1; s1[ 1 ] = 0; s1[ 2 ] = 0; }
            { const double l = hypot3( s1[ 0 ], s1[ 1 ], s1[ 2 ] );
              if ( l != 0 ) { s1[ 0 ] /= l; s1[ 1 ] /= l; s1[ 2 ] /= l; } }
            double s2[ 3 ];
            s2[ 0 ] = d[ 1 ] * s1[ 2 ] - d[ 2 ] * s1[ 1 ];
            s2[ 1 ] = d[ 2 ] * s1[ 0 ] - d[ 0 ] * s1[ 2 ];
            s2[ 2 ] = d[ 0 ] * s1[ 1 ] - d[ 1 ] * s1[ 0 ];
            std::vector<int> row;
            const double t = (double)i / ( n - 1 );
            const std::array<double, 2> dd = dataFn( i, t );
            for ( int j = 0; j < sides; ++j )
            {
                const double a = (double)j / sides * TAU;
                const double r = p.r;
                row.push_back( A.v(
                    p.x + ( s1[ 0 ] * std::cos( a ) + s2[ 0 ] * std::sin( a ) ) * r,
                    p.y + ( s1[ 1 ] * std::cos( a ) + s2[ 1 ] * std::sin( a ) ) * r * p.sq,
                    p.z + ( s1[ 2 ] * std::cos( a ) + s2[ 2 ] * std::sin( a ) ) * r,
                    0.5 - p.z, part, dd[ 0 ], dd[ 1 ] ) );
            }
            rows.push_back( row );
        }
        for ( size_t i = 0; i + 1 < rows.size(); ++i )
            for ( int j = 0; j < sides; ++j )
            {
                const int a = rows[ i ][ (size_t)j ], b = rows[ i ][ (size_t)( j + 1 ) % sides ];
                const int c = rows[ i + 1 ][ (size_t)( j + 1 ) % sides ], d = rows[ i + 1 ][ (size_t)j ];
                A.idx.push_back( a ); A.idx.push_back( d ); A.idx.push_back( b );
                A.idx.push_back( b ); A.idx.push_back( d ); A.idx.push_back( c );
            }
        if ( caps )
        {
            const std::vector<int>& last = rows[ rows.size() - 1 ];
            const Pt5& p = pts[ pts.size() - 1 ];
            const std::array<double, 2> dd = dataFn( n - 1, 1.0 );
            const int c = A.v( p.x, p.y, p.z, 0.5 - p.z, part, dd[ 0 ], dd[ 1 ] );
            for ( int j = 0; j < sides; ++j ) { A.idx.push_back( last[ (size_t)j ] ); A.idx.push_back( c ); A.idx.push_back( last[ (size_t)( j + 1 ) % sides ] ); }
        }
    }

    // southern stingray: rhombic disc that undulates; spotted eagle ray: pointed, swept wings
    inline void rayGeometry( MeshData& A, int lod, bool eagle )
    {
        const int nA = lod ? 20 : 44, nR = lod ? 4 : 9;
        // disc outline (right half, x >= 0, from the snout clockwise to the tail)
        std::vector<P2> half;
        if ( eagle )
        {
            const double h[][2] = { {0,0.27},{0.05,0.25},{0.07,0.19},{0.2,0.12},{0.36,0.04},{0.5,-0.07},{0.42,-0.09},{0.26,-0.11},{0.13,-0.17},{0.04,-0.2},{0,-0.2} };
            for ( auto& e : h ) half.push_back( { e[ 0 ], e[ 1 ] } );
        }
        else
        {
            const double h[][2] = { {0,0.43},{0.08,0.37},{0.3,0.17},{0.47,0.02},{0.5,-0.03},{0.44,-0.12},{0.26,-0.3},{0.12,-0.4},{0,-0.42} };
            for ( auto& e : h ) half.push_back( { e[ 0 ], e[ 1 ] } );
        }
        std::vector<P2> poly( half );
        for ( int i = (int)half.size() - 2; i >= 1; --i ) poly.push_back( { -half[ (size_t)i ].u, half[ (size_t)i ].v } );
        const auto outlineAt = [&poly]( double a )
        {
            const double dx = std::sin( a ), dz = std::cos( a );
            double best = 0;
            for ( size_t i = 0; i < poly.size(); ++i )
            {
                const P2& p = poly[ i ]; const P2& q = poly[ ( i + 1 ) % poly.size() ];
                const double ex = q.u - p.u, ez = q.v - p.v;
                const double den = dx * ez - dz * ex;
                if ( std::abs( den ) < 1e-9 ) continue;
                const double t = ( p.u * ez - p.v * ex ) / den;
                const double u = ( p.u * dz - p.v * dx ) / den;
                if ( t > 0 && u >= 0 && u <= 1 ) best = std::max( best, t );
            }
            return best;
        };
        const double cz = eagle ? 0.23 : 0.07; // disc centre
        const double thick = eagle ? 0.07 : 0.06;
        for ( int si = 0; si < 2; ++si )
        {
            const int side = ( si == 0 ) ? 1 : -1;
            std::vector<std::vector<int>> rows;
            const int centre = A.v( 0, side * thick * ( side > 0 ? 1 : 0.4 ), cz, 0.5 - cz, P_DISC, 0, side );
            for ( int k = 1; k <= nR; ++k )
            {
                const double s = (double)k / nR;
                std::vector<int> row;
                for ( int j = 0; j < nA; ++j )
                {
                    const double a = (double)j / nA * TAU;
                    const double r = outlineAt( a ) * s;
                    const double x = std::sin( a ) * r, z = cz + std::cos( a ) * r;
                    // body dome over the middle, thin margins
                    const double body = std::exp( -( x * x ) / ( eagle ? 0.012 : 0.02 )
                                                - std::pow( ( z - cz ) / 0.28, 2 ) );
                    const double y = side * ( thick * body * ( side > 0 ? 1 : 0.45 ) + 0.004 * ( 1 - s ) );
                    row.push_back( A.v( x, y, z, 0.5 - z, P_DISC, std::abs( x ) / 0.5, side ) );
                }
                rows.push_back( row );
            }
            for ( int j = 0; j < nA; ++j )
            {
                const int j1 = ( j + 1 ) % nA;
                if ( side > 0 ) { A.idx.push_back( centre ); A.idx.push_back( rows[ 0 ][ (size_t)j ] ); A.idx.push_back( rows[ 0 ][ (size_t)j1 ] ); }
                else { A.idx.push_back( centre ); A.idx.push_back( rows[ 0 ][ (size_t)j1 ] ); A.idx.push_back( rows[ 0 ][ (size_t)j ] ); }
                for ( int k = 0; k < nR - 1; ++k )
                {
                    const int a = rows[ (size_t)k ][ (size_t)j ], b = rows[ (size_t)k ][ (size_t)j1 ];
                    const int c = rows[ (size_t)k + 1 ][ (size_t)j1 ], d = rows[ (size_t)k + 1 ][ (size_t)j ];
                    if ( side > 0 ) { A.idx.push_back( a ); A.idx.push_back( d ); A.idx.push_back( b ); A.idx.push_back( b ); A.idx.push_back( d ); A.idx.push_back( c ); }
                    else { A.idx.push_back( a ); A.idx.push_back( b ); A.idx.push_back( d ); A.idx.push_back( b ); A.idx.push_back( c ); A.idx.push_back( d ); }
                }
            }
        }
        const auto zeroFn = []( int, double ) { return std::array<double, 2>{ 0.0, 0.0 }; };
        // eyes on top
        if ( lod == 0 )
        {
            for ( int si = 0; si < 2; ++si )
            {
                const double s = ( si == 0 ) ? 1.0 : -1.0;
                const double ex = s * ( eagle ? 0.09 : 0.06 ), ez = cz + ( eagle ? 0.13 : 0.16 );
                std::vector<Pt5> pts = {
                    { ex, thick * 0.7, ez + 0.012, 0.004, 1 }, { ex, thick * 0.85, ez, 0.013, 1 },
                    { ex, thick * 0.9, ez - 0.012, 0.004, 1 } };
                tube( A, pts, 6, P_EYE, zeroFn );
            }
        }
        // tail: long whip (the eagle ray's is three times the disc length)
        const double tl = eagle ? 1.0 : 0.62;
        const double tz0 = cz - ( eagle ? 0.19 : 0.4 );
        std::vector<Pt5> tp;
        const int nT = lod ? 4 : 10;
        for ( int i = 0; i <= nT; ++i )
        {
            const double t = (double)i / nT;
            tp.push_back( { 0, 0.01 - t * 0.01, tz0 - t * tl, ( eagle ? 0.014 : 0.026 ) * ( 1 - t ) + 0.002, 0.8 } );
        }
        const auto oneFn = []( int, double ) { return std::array<double, 2>{ 0.0, 1.0 }; };
        tube( A, tp, lod ? 3 : 5, P_WHIP, oneFn );
    }

    // Green sea turtle (carapace length ~0.72 of the total length 1, head forward).
    inline void turtleGeometry( MeshData& A, int lod )
    {
        const double L = 0.72, W = 0.56, Hc = 0.2, zc = -0.02;
        const int nA = lod ? 14 : 30, nR = lod ? 3 : 7;
        const auto rim = [L, W]( double a )
        {
            const double s = std::sin( a ), c = std::cos( a );
            const double r = 1.0 / std::sqrt( ( s * s ) / ( W * W / 4 ) + ( c * c ) / ( L * L / 4 ) );
            return r * ( 1 - 0.12 * std::pow( std::max( 0.0, -c ), 3.0 ) ) * ( 1 + 0.04 * std::max( 0.0, c ) );
        };
        for ( int ti = 0; ti < 2; ++ti )
        {
            const bool top = ( ti == 0 );
            std::vector<std::vector<int>> rows;
            const int centre = A.v( 0, top ? Hc : -0.07, zc, 0.5 - zc, top ? P_CARAPACE : P_SKIN, 0, top ? 0 : 2 );
            for ( int k = 1; k <= nR; ++k )
            {
                const double s = (double)k / nR;
                std::vector<int> row;
                for ( int j = 0; j < nA; ++j )
                {
                    const double a = (double)j / nA * TAU;
                    const double r = rim( a ) * s;
                    const double x = std::sin( a ) * r, z = zc + std::cos( a ) * r;
                    const double y = top ? Hc * std::pow( 1 - s * s, 0.6 ) * ( 1 - 0.1 * std::cos( a ) ) - 0.02 * s * s
                                         : -0.07 * ( 1 - s * s * s ) - 0.015;
                    row.push_back( A.v( x, y, z, 0.5 - z, top ? P_CARAPACE : P_SKIN, x / ( W / 2 ), top ? ( z - zc ) / ( L / 2 ) : 2 ) );
                }
                rows.push_back( row );
            }
            for ( int j = 0; j < nA; ++j )
            {
                const int j1 = ( j + 1 ) % nA;
                if ( top ) { A.idx.push_back( centre ); A.idx.push_back( rows[ 0 ][ (size_t)j ] ); A.idx.push_back( rows[ 0 ][ (size_t)j1 ] ); }
                else { A.idx.push_back( centre ); A.idx.push_back( rows[ 0 ][ (size_t)j1 ] ); A.idx.push_back( rows[ 0 ][ (size_t)j ] ); }
                for ( int k = 0; k < nR - 1; ++k )
                {
                    const int a = rows[ (size_t)k ][ (size_t)j ], b = rows[ (size_t)k ][ (size_t)j1 ];
                    const int c = rows[ (size_t)k + 1 ][ (size_t)j1 ], d = rows[ (size_t)k + 1 ][ (size_t)j ];
                    if ( top ) { A.idx.push_back( a ); A.idx.push_back( d ); A.idx.push_back( b ); A.idx.push_back( b ); A.idx.push_back( d ); A.idx.push_back( c ); }
                    else { A.idx.push_back( a ); A.idx.push_back( b ); A.idx.push_back( d ); A.idx.push_back( b ); A.idx.push_back( c ); A.idx.push_back( d ); }
                }
            }
        }
        const auto oneFn = []( int, double ) { return std::array<double, 2>{ 0.0, 1.0 }; };
        const auto zeroFn = []( int, double ) { return std::array<double, 2>{ 0.0, 0.0 }; };
        // head and neck (w = 1: head skin)
        const int sides = lod ? 5 : 9;
        std::vector<Pt5> neck = {
            { 0, 0.0, zc + L / 2 - 0.08, 0.075, 0.75 }, { 0, 0.01, zc + L / 2 + 0.02, 0.065, 0.8 },
            { 0, 0.02, zc + L / 2 + 0.1, 0.07, 0.85 }, { 0, 0.02, zc + L / 2 + 0.16, 0.06, 0.8 },
            { 0, 0.0, zc + L / 2 + 0.2, 0.03, 0.7 } };
        tube( A, neck, sides, P_SKIN, oneFn );
        // eyes
        if ( lod == 0 )
            for ( int si = 0; si < 2; ++si )
            {
                const double s = ( si == 0 ) ? 1.0 : -1.0;
                const double ex = s * 0.052, ez = zc + L / 2 + 0.13;
                std::vector<Pt5> pts = {
                    { ex, 0.035, ez + 0.012, 0.004, 1 }, { ex * 1.08, 0.037, ez, 0.013, 1 },
                    { ex, 0.035, ez - 0.012, 0.004, 1 } };
                tube( A, pts, 6, P_EYE, zeroFn );
            }
        // flippers: flattened tapered tubes from the shoulders (w = flipper id, z = distance along)
        const auto flipper = [&]( int id, double x0, double z0, const double dir[ 3 ], double len, double width )
        {
            std::vector<Pt5> pts;
            const int n = lod ? 4 : 8;
            for ( int i = 0; i <= n; ++i )
            {
                const double t = (double)i / n;
                // paddle: widest a third of the way out, curving back toward the tip
                const double w = width * ( 0.55 + 0.9 * std::sin( PI * std::min( 1.0, 0.15 + t * 0.95 ) ) ) * ( 1 - 0.7 * t * t );
                const double x = x0 + dir[ 0 ] * len * t, z = z0 + dir[ 2 ] * len * t - len * 0.25 * t * t;
                pts.push_back( { x, -0.03 - t * 0.02, z, w, 0.22 } );
            }
            const std::function<std::array<double, 2>( int, double )> fn =
                [id]( int, double t ) { return std::array<double, 2>{ t, (double)id }; };
            tube( A, pts, lod ? 4 : 7, P_FLIPPER, fn );
        };
        const double s2 = std::sqrt( 0.5 );
        { const double d[ 3 ] = { s2 * 1.2, 0, s2 * 0.2 }; flipper( 0, 0.2, zc + 0.2, d, 0.48, 0.07 ); }
        { const double d[ 3 ] = { -s2 * 1.2, 0, s2 * 0.2 }; flipper( 1, -0.2, zc + 0.2, d, 0.48, 0.07 ); }
        { const double d[ 3 ] = { 0.8, 0, -0.6 }; flipper( 2, 0.16, zc - 0.28, d, 0.2, 0.06 ); }
        { const double d[ 3 ] = { -0.8, 0, -0.6 }; flipper( 3, -0.16, zc - 0.28, d, 0.2, 0.06 ); }
        // short tail
        std::vector<Pt5> tail = { { 0, -0.02, zc - L / 2 + 0.02, 0.035, 0.6 }, { 0, -0.03, zc - L / 2 - 0.08, 0.004, 0.6 } };
        tube( A, tail, lod ? 3 : 5, P_SKIN, oneFn );
    }

    // =====================================================================================
    // MeshData.build(): Float32Array stores + computeVertexNormals + seam averaging
    inline Geo buildGeo( MeshData& M )
    {
        Geo g;
        const int nv = M.nv();
        g.pos.resize( (size_t)nv * 3 ); g.dat.resize( (size_t)nv * 4 );
        for ( size_t i = 0; i < g.pos.size(); ++i ) g.pos[ i ] = (float)M.pos[ i ];
        for ( size_t i = 0; i < g.dat.size(); ++i ) g.dat[ i ] = (float)M.dat[ i ];
        g.idx.assign( M.idx.begin(), M.idx.end() );
        g.nrm.assign( (size_t)nv * 3, 0.0f );
        const std::vector<uint32_t>& I = g.idx;
        for ( size_t i = 0; i + 2 < I.size(); i += 3 )
        {
            const uint32_t a = I[ i ], b = I[ i + 1 ], c = I[ i + 2 ];
            // cb = pC - pB, ab = pA - pB, cb.cross( ab )
            const double cbx = (double)g.pos[ (size_t)c * 3 ] - g.pos[ (size_t)b * 3 ];
            const double cby = (double)g.pos[ (size_t)c * 3 + 1 ] - g.pos[ (size_t)b * 3 + 1 ];
            const double cbz = (double)g.pos[ (size_t)c * 3 + 2 ] - g.pos[ (size_t)b * 3 + 2 ];
            const double abx = (double)g.pos[ (size_t)a * 3 ] - g.pos[ (size_t)b * 3 ];
            const double aby = (double)g.pos[ (size_t)a * 3 + 1 ] - g.pos[ (size_t)b * 3 + 1 ];
            const double abz = (double)g.pos[ (size_t)a * 3 + 2 ] - g.pos[ (size_t)b * 3 + 2 ];
            const double nx = cby * abz - cbz * aby;
            const double ny = cbz * abx - cbx * abz;
            const double nz = cbx * aby - cby * abx;
            const uint32_t id[ 3 ] = { a, b, c };
            for ( int e = 0; e < 3; ++e )
            {
                const size_t o = (size_t)id[ e ] * 3;
                g.nrm[ o ] = (float)( (double)g.nrm[ o ] + nx );
                g.nrm[ o + 1 ] = (float)( (double)g.nrm[ o + 1 ] + ny );
                g.nrm[ o + 2 ] = (float)( (double)g.nrm[ o + 2 ] + nz );
            }
        }
        for ( int i = 0; i < nv; ++i )
        {
            const size_t o = (size_t)i * 3;
            double x = g.nrm[ o ], y = g.nrm[ o + 1 ], z = g.nrm[ o + 2 ];
            double l = hypot3( x, y, z );
            if ( !( l != 0 ) ) l = 1; // Vector3.normalize: divideScalar( length() || 1 )
            g.nrm[ o ] = (float)( x / l ); g.nrm[ o + 1 ] = (float)( y / l ); g.nrm[ o + 2 ] = (float)( z / l );
        }
        for ( const auto& s : M.seams )
        {
            const int a = s.first, b = s.second;
            double x = (double)g.nrm[ (size_t)a * 3 ] + g.nrm[ (size_t)b * 3 ];
            double y = (double)g.nrm[ (size_t)a * 3 + 1 ] + g.nrm[ (size_t)b * 3 + 1 ];
            double z = (double)g.nrm[ (size_t)a * 3 + 2 ] + g.nrm[ (size_t)b * 3 + 2 ];
            double l = hypot3( x, y, z );
            if ( !( l != 0 ) ) l = 1;
            x /= l; y /= l; z /= l;
            g.nrm[ (size_t)a * 3 ] = g.nrm[ (size_t)b * 3 ] = (float)x;
            g.nrm[ (size_t)a * 3 + 1 ] = g.nrm[ (size_t)b * 3 + 1 ] = (float)y;
            g.nrm[ (size_t)a * 3 + 2 ] = g.nrm[ (size_t)b * 3 + 2 ] = (float)z;
        }
        return g;
    }

    // Whole fish (pose 'swim'): opts lod 0..3, fins on, eyes at lod 0.
    inline Geo fishGeometry( const SpeciesDef& S, int lod )
    {
        const bool dead = false, mouth = false;
        const double u0 = 0, u1 = 1;
        MeshData M;
        buildBody( M, S, lod, mouth, u0, u1 );
        const auto has = [u0, u1]( double u ) { return u >= u0 && u <= u1; };
        // main(segs): lod < 3 keeps every segment, otherwise only the last one
        const auto mainSegs = [lod]( const std::vector<FinSeg>& all )
        {
            std::vector<FinSeg> out;
            if ( lod < 3 ) out = all;
            else if ( ! all.empty() ) out.push_back( all.back() );
            return out;
        };
        std::vector<FinSeg> dorsal, anal;
        for ( const FinSeg& d : S.dorsal ) if ( has( d.from ) ) dorsal.push_back( d );
        dorsal = mainSegs( dorsal );
        midlineFins( M, S, dorsal, 1, lod, dead );
        if ( lod < 3 )
        {
            for ( const FinSeg& d : S.anal ) if ( has( d.from ) ) anal.push_back( d );
            midlineFins( M, S, anal, -1, lod, dead );
        }
        if ( u1 >= 1 ) caudalFin( M, S, lod, dead );
        if ( has( S.pectoral.u ) && lod < 3 )
            pairedFins( M, S, S.pectoral.u, S.pectoral.y, S.pectoral.len, S.pectoral.base,
                        S.pectoral.rays, S.pectoral.shape, S.pectoral.spread, P_PECTORAL, lod, dead );
        if ( S.pelvic.has && has( S.pelvic.u ) && lod < 2 )
            pairedFins( M, S, S.pelvic.u, 0, S.pelvic.len, 0, S.pelvic.rays, 0, 0, P_PELVIC, lod, dead );
        if ( S.finlets.has && lod < 2 && u1 >= 1 ) finlets( M, S, lod );
        if ( lod == 0 && has( S.eye.u ) ) eyes( M, S, lod );
        return buildGeo( M );
    }

    // =====================================================================================
    // FishMaterial.js -- the counter-shaded skin colour, evaluated per vertex
    inline void mix3( const double a[3], const double b[3], double t, double out[3] )
    {
        out[ 0 ] = a[ 0 ] + ( b[ 0 ] - a[ 0 ] ) * t;
        out[ 1 ] = a[ 1 ] + ( b[ 1 ] - a[ 1 ] ) * t;
        out[ 2 ] = a[ 2 ] + ( b[ 2 ] - a[ 2 ] ) * t;
    }
    inline void scale3( const double a[3], double k, double out[3] )
    { out[ 0 ] = a[ 0 ] * k; out[ 1 ] = a[ 1 ] * k; out[ 2 ] = a[ 2 ] * k; }

    // fn fishEyeCol (cloudy = 0): pupil, iris with radial streaks, dark rim
    inline void eyeCol( double r, double ang, const double iris[3], double out[3] )
    {
        const double streak = std::sin( ang * 26.0 ) * 0.5 + 0.5;
        const double irisL = iris[ 0 ] * 0.3 + iris[ 1 ] * 0.59 + iris[ 2 ] * 0.11;
        const double k = std::min( 1.0, 0.36 / std::max( irisL, 1e-3 ) ) * ( 0.6 + 0.45 * streak )
                       * ( smoothstep( 0.55, 0.72, r ) * 0.45 + 0.5 );
        double e[ 3 ]; scale3( iris, k, e );
        const double ring = smoothstep( 0.8, 0.97, r );
        const double rim[ 3 ] = { 0.025, 0.025, 0.028 };
        mix3( e, rim, ring, e );
        const double pupil[ 3 ] = { 0.004, 0.005, 0.007 };
        const double t2[ 3 ] = { e[ 0 ], e[ 1 ], e[ 2 ] };
        mix3( t2, pupil, 1.0 - smoothstep( 0.5, 0.56, r ), out );
    }

    // The reference's surface() body/fin/eye colour at one vertex: h = aData.w (height fraction),
    // t = aData.z (fins: along the ray).
    inline void skinColor( int spIdx, int part, double h, double t, double out[3] )
    {
        const SpeciesDef& S = SPECIES_TABLE[ spIdx ];
        const SkinDef& K = SKIN_TABLE[ spIdx ];
        double back[ 3 ], flank[ 3 ], belly[ 3 ], fin[ 3 ], edge[ 3 ];
        hexToRgb( K.back, back ); hexToRgb( K.flank, flank ); hexToRgb( K.belly, belly );
        hexToRgb( K.fin, fin ); hexToRgb( K.edge, edge );
        if ( part == P_EYE )
        {
            const double rr = hypot2( t, h );
            const double ang = std::atan2( h, t );
            double iris[ 3 ]; hexToRgb( S.iris, iris );
            double c[ 3 ]; eyeCol( rr, ang, iris, c );
            double f[ 3 ]; scale3( flank, 0.6, f );
            mix3( c, f, smoothstep( 0.93, 1.0, rr ), out );
            return;
        }
        if ( part == P_FINLET ) { out[ 0 ] = fin[ 0 ]; out[ 1 ] = fin[ 1 ]; out[ 2 ] = fin[ 2 ]; return; }
        if ( part > 0.5 && part < 7.5 )
        {
            double c[ 3 ]; mix3( fin, edge, smoothstep( 0.4, 1.0, t ), c );
            scale3( c, smoothstep( 0.0, 0.15, t ) * 0.2 + 0.8, c );
            if ( part == P_PECTORAL || part == P_PELVIC ) scale3( c, 0.85 + 0.25 * smoothstep( 0.2, 1.0, t ), c );
            out[ 0 ] = c[ 0 ]; out[ 1 ] = c[ 1 ]; out[ 2 ] = c[ 2 ];
            return;
        }
        if ( part == P_DISC )
        {
            const double* c = ( h > 0 ) ? back : belly;
            out[ 0 ] = c[ 0 ]; out[ 1 ] = c[ 1 ]; out[ 2 ] = c[ 2 ];
            return;
        }
        if ( part == P_WHIP ) { out[ 0 ] = fin[ 0 ]; out[ 1 ] = fin[ 1 ]; out[ 2 ] = fin[ 2 ]; return; }
        if ( part == P_CARAPACE ) { mix3( back, flank, 0.5, out ); return; }
        if ( part == P_SKIN || part == P_FLIPPER )
        {
            if ( part == P_SKIN && h > 1.5 ) { out[ 0 ] = belly[ 0 ]; out[ 1 ] = belly[ 1 ]; out[ 2 ] = belly[ 2 ]; return; }
            double f[ 3 ]; scale3( fin, 0.9, f );
            mix3( f, edge, 0.18, out );
            return;
        }
        const double tBack = smoothstep( 0.2, 0.75, h );
        const double tBelly = 1.0 - smoothstep( -0.7, -0.1, h );
        double c[ 3 ]; mix3( flank, back, tBack, c );
        mix3( c, belly, tBelly, out );
    }

    // The exported 13-float vertex records: model-local frame (+Y body axis, +Z up, +X lateral),
    // the baked colour and the reference's aData.
    inline void exportGeo( Geo& g, int spIdx )
    {
        const int nv = g.nv();
        g.verts.assign( (size_t)nv * 13, 0.0f );
        g.ind.assign( g.idx.begin(), g.idx.end() );
        for ( int v = 0; v < nv; ++v )
        {
            const size_t o = (size_t)v * 13, p = (size_t)v * 3, q = (size_t)v * 4;
            const int part = (int)std::floor( g.dat[ q + 1 ] + 0.01f );
            double col[ 3 ];
            skinColor( spIdx, part, g.dat[ q + 3 ], g.dat[ q + 2 ], col );
            g.verts[ o ] = g.pos[ p ]; g.verts[ o + 1 ] = g.pos[ p + 2 ]; g.verts[ o + 2 ] = g.pos[ p + 1 ];
            g.verts[ o + 3 ] = g.nrm[ p ]; g.verts[ o + 4 ] = g.nrm[ p + 2 ]; g.verts[ o + 5 ] = g.nrm[ p + 1 ];
            g.verts[ o + 6 ] = (float)col[ 0 ]; g.verts[ o + 7 ] = (float)col[ 1 ]; g.verts[ o + 8 ] = (float)col[ 2 ];
            g.verts[ o + 9 ] = g.dat[ q ]; g.verts[ o + 10 ] = g.dat[ q + 1 ];
            g.verts[ o + 11 ] = g.dat[ q + 2 ]; g.verts[ o + 12 ] = g.dat[ q + 3 ];
        }
    }

    // =====================================================================================
    // ShoreField.js -- off-line wave arrival field (Fast Marching) for the breaker exposure
    // the bay groups avoid. Same Float32Array stores as the reference.
    struct MinHeap
    {
        std::vector<double> keys;
        std::vector<int> vals;
        size_t size = 0;
        explicit MinHeap( size_t cap ) { keys.resize( cap ); vals.resize( cap ); }
        void push( double k, int v )
        {
            size_t i = size ++;
            while ( i > 0 )
            {
                const size_t p = ( i - 1 ) >> 1;
                if ( keys[ p ] <= k ) break;
                keys[ i ] = keys[ p ]; vals[ i ] = vals[ p ];
                i = p;
            }
            keys[ i ] = k; vals[ i ] = v;
        }
        int pop()
        {
            const int top = vals[ 0 ];
            const double k = keys[ -- size ]; const int v = vals[ size ];
            size_t i = 0;
            const size_t n = size;
            while ( true )
            {
                size_t c = 2 * i + 1;
                if ( c >= n ) break;
                if ( c + 1 < n && keys[ c + 1 ] < keys[ c ] ) c ++;
                if ( keys[ c ] >= k ) break;
                keys[ i ] = keys[ c ]; vals[ i ] = vals[ c ];
                i = c;
            }
            keys[ i ] = k; vals[ i ] = v;
            return top;
        }
    };

    struct ShoreField
    {
        int res = 512;
        double cellSize = 0, origin = 0, size = 0;
        std::vector<float> data;   // r = arrival time, g/b = direction * exposure, a = shoreline time
        std::vector<float> depth;
    };

    inline ShoreField computeShoreField( const reef::TerrainView& terrain, int res = 512 )
    {
        ShoreField F;
        F.res = res;
        const double size = twGen::SIZE, origin = terrain.origin;
        const double h = size / ( res * 1.0 );
        F.cellSize = h; F.origin = origin; F.size = size;
        const int N = res * res;
        const double GRAVITY = 9.81;
        const double maxDepth = 25, minDepth = 0.25;
        // App.js: swellDir = WORLD.swellDir.normalize()
        const double sl0 = std::hypot( -0.12, -1.0 );
        const double sdx = -0.12 / sl0, sdz = -1.0 / sl0;
        const double sl = std::hypot( sdx, sdz );

        std::vector<float> depth( (size_t)N ), speed( (size_t)N );
        for ( int j = 0; j < res; ++j )
        {
            const double z = origin + ( j + 0.5 ) * h;
            for ( int i = 0; i < res; ++i )
            {
                const double x = origin + ( i + 0.5 ) * h;
                const double d = 0.0 - terrain.heightAt( x, z );
                depth[ (size_t)( j * res + i ) ] = (float)d;
                speed[ (size_t)( j * res + i ) ] = (float)( d > 0 ? std::sqrt( GRAVITY * std::min( std::max( d, minDepth ), maxDepth ) ) : 0.0 );
            }
        }
        std::vector<float> T( (size_t)N, std::numeric_limits<float>::infinity() );
        std::vector<unsigned char> state( (size_t)N, 0 ); // 0 far, 1 trial, 2 known
        MinHeap heap( (size_t)N * 4 );
        const double c0 = std::sqrt( GRAVITY * maxDepth );
        // plane-wave initial condition on the border water cells
        for ( int j = 0; j < res; ++j ) for ( int i = 0; i < res; ++i )
        {
            if ( i != 0 && j != 0 && i != res - 1 && j != res - 1 ) continue;
            const int k = j * res + i;
            if ( speed[ (size_t)k ] <= 0 ) continue;
            const double x = origin + ( i + 0.5 ) * h, z = origin + ( j + 0.5 ) * h;
            T[ (size_t)k ] = (float)( ( x * sdx + z * sdz ) / c0 + size );
            state[ (size_t)k ] = 1;
            heap.push( (double)T[ (size_t)k ], k );
        }
        const auto solve = [&]( int i, int j )
        {
            const int k = j * res + i;
            const double c = speed[ (size_t)k ];
            if ( c <= 0 ) return std::numeric_limits<double>::infinity();
            const double f = h / c;
            const double inf = std::numeric_limits<double>::infinity();
            const double tx = std::min(
                ( i > 0 && state[ (size_t)( k - 1 ) ] == 2 ) ? (double)T[ (size_t)( k - 1 ) ] : inf,
                ( i < res - 1 && state[ (size_t)( k + 1 ) ] == 2 ) ? (double)T[ (size_t)( k + 1 ) ] : inf );
            const double tz = std::min(
                ( j > 0 && state[ (size_t)( k - res ) ] == 2 ) ? (double)T[ (size_t)( k - res ) ] : inf,
                ( j < res - 1 && state[ (size_t)( k + res ) ] == 2 ) ? (double)T[ (size_t)( k + res ) ] : inf );
            const double a = std::min( tx, tz ), b = std::max( tx, tz );
            if ( ! std::isfinite( b ) || b - a >= f ) return a + f;
            return 0.5 * ( a + b + std::sqrt( 2 * f * f - ( a - b ) * ( a - b ) ) );
        };
        while ( heap.size > 0 )
        {
            const int k = heap.pop();
            if ( state[ (size_t)k ] == 2 ) continue;
            state[ (size_t)k ] = 2;
            const int i = k % res, j = (int)( k / res );
            const int nb[ 4 ][ 2 ] = { { i - 1, j }, { i + 1, j }, { i, j - 1 }, { i, j + 1 } };
            for ( int e = 0; e < 4; ++e )
            {
                const int ni = nb[ e ][ 0 ], nj = nb[ e ][ 1 ];
                if ( ni < 0 || nj < 0 || ni >= res || nj >= res ) continue;
                const int nk = nj * res + ni;
                if ( state[ (size_t)nk ] == 2 || speed[ (size_t)nk ] <= 0 ) continue;
                const double t = solve( ni, nj );
                if ( t < (double)T[ (size_t)nk ] )
                {
                    T[ (size_t)nk ] = (float)t;
                    state[ (size_t)nk ] = 1;
                    heap.push( t, nk );
                }
            }
        }
        // Extend a field onto land one ring of cells per pass (average of the known neighbours + inc).
        const auto extend = [&]( std::vector<float>& Fld, int passes, double inc )
        {
            std::vector<float> prev( (size_t)N );
            for ( int pass = 0; pass < passes; ++pass )
            {
                prev = Fld;
                bool changed = false;
                for ( int j = 0; j < res; ++j ) for ( int i = 0; i < res; ++i )
                {
                    const int k = j * res + i;
                    if ( std::isfinite( (double)prev[ (size_t)k ] ) ) continue;
                    double s = 0; int n = 0;
                    if ( i > 0 && std::isfinite( (double)prev[ (size_t)( k - 1 ) ] ) ) { s += prev[ (size_t)( k - 1 ) ]; n ++; }
                    if ( i < res - 1 && std::isfinite( (double)prev[ (size_t)( k + 1 ) ] ) ) { s += prev[ (size_t)( k + 1 ) ]; n ++; }
                    if ( j > 0 && std::isfinite( (double)prev[ (size_t)( k - res ) ] ) ) { s += prev[ (size_t)( k - res ) ]; n ++; }
                    if ( j < res - 1 && std::isfinite( (double)prev[ (size_t)( k + res ) ] ) ) { s += prev[ (size_t)( k + res ) ]; n ++; }
                    if ( n > 0 ) { Fld[ (size_t)k ] = (float)( s / n + inc ); changed = true; }
                }
                if ( ! changed ) break;
            }
        };
        // arrival time at the nearest shoreline, extended unchanged onto land (swash timing)
        std::vector<float> Tshore( T );
        extend( Tshore, 40, 0 );
        // extend T onto land (so the swash zone has a continuous phase), continuing slowly up the beach
        std::vector<float> Tfilled( T );
        extend( Tfilled, 24, h / 1.5 );
        // smooth to remove first-order FMM kinks (keeps phase monotonic)
        std::vector<float> Ts( Tfilled );
        for ( int it = 0; it < 3; ++it )
        {
            std::vector<float> out( (size_t)N );
            for ( int j = 0; j < res; ++j ) for ( int i = 0; i < res; ++i )
            {
                const int k = j * res + i;
                if ( ! std::isfinite( (double)Ts[ (size_t)k ] ) ) { out[ (size_t)k ] = Ts[ (size_t)k ]; continue; }
                double s = Ts[ (size_t)k ] * 4, w = 4;
                const int d4[ 4 ][ 2 ] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
                for ( int e = 0; e < 4; ++e )
                {
                    const int ni = i + d4[ e ][ 0 ], nj = j + d4[ e ][ 1 ];
                    if ( ni < 0 || nj < 0 || ni >= res || nj >= res ) continue;
                    const double v = Ts[ (size_t)( nj * res + ni ) ];
                    if ( std::isfinite( v ) ) { s += v; w ++; }
                }
                out[ (size_t)k ] = (float)( s / w );
            }
            Ts = out;
        }
        // directions + exposure
        F.data.assign( (size_t)N * 4, 0.0f );
        for ( int j = 0; j < res; ++j ) for ( int i = 0; i < res; ++i )
        {
            const int k = j * res + i;
            const double t = Ts[ (size_t)k ];
            const auto g = []( double a, double b ) { return ( std::isfinite( a ) && std::isfinite( b ) ) ? ( a - b ) : 0.0; };
            const double tl = i > 0 ? Ts[ (size_t)( k - 1 ) ] : t, tr = i < res - 1 ? Ts[ (size_t)( k + 1 ) ] : t;
            const double td = j > 0 ? Ts[ (size_t)( k - res ) ] : t, tu = j < res - 1 ? Ts[ (size_t)( k + res ) ] : t;
            double gx = g( tr, tl ), gz = g( tu, td );
            if ( gx == 0 && std::isfinite( tr ) && std::isfinite( t ) ) gx = tr - t;
            if ( gz == 0 && std::isfinite( tu ) && std::isfinite( t ) ) gz = tu - t;
            const double len0 = std::hypot( gx, gz );
            const double len = ( len0 != 0 ) ? len0 : 1.0;
            const double dx = gx / len, dz = gz / len;
            // exposure: how directly the local wave direction faces the incoming swell
            const double align = ( dx * sdx + dz * sdz ) / sl;
            const double exposure = std::min( 1.0, std::max( 0.02, align * 1.4 + 0.1 ) );
            F.data[ (size_t)k * 4 ] = (float)( std::isfinite( t ) ? t : 1e5 );
            F.data[ (size_t)k * 4 + 1 ] = (float)( dx * exposure );
            F.data[ (size_t)k * 4 + 2 ] = (float)( dz * exposure );
            F.data[ (size_t)k * 4 + 3 ] = (float)( std::isfinite( (double)Tshore[ (size_t)k ] ) ? (double)Tshore[ (size_t)k ] : ( std::isfinite( t ) ? t : 1e5 ) );
        }
        F.depth = depth;
        return F;
    }

    // =====================================================================================
    // Fish.js -- the school layout: 62 groups, 1996 individuals
    struct Behaviour
    {
        const char* name; const char* model; int modeId;
        double len0, len1, cruise, maxSpeed, burst, accel, sep, nbr, wSep, wAli, wCoh, wGoal, flee;
        double depth0, depth1, homeRadius, amp, freq0, freq1, ceiling, minDepth, band0, band1;
    };
// ---- generated from reference/src/world/Fish.js (BEHAVIOUR, merged with base) ----
static const Behaviour BEHAVIOUR_TABLE[] = {
    /* sergeant      */ { "sergeant", "sergeant", 2, 0.12, 0.17, 0.6, 2.0, 6.0, 4.0, 2.0, 5.0, 5.0, 0.6, 0.6, 1.0, 3.2, 0.08, 0.3, 2.0, 0.09, 2.0, 0.9, -0.7, 1.2, 1.5, 6.0 },
    /* chromis       */ { "chromis", "chromis", 2, 0.08, 0.11, 0.8, 2.5, 7.0, 5.0, 2.2, 6.0, 5.0, 0.5, 0.5, 1.0, 3.0, 0.12, 0.45, 3.0, 0.1, 2.5, 0.9, -0.7, 1.2, 4.0, 16.0 },
    /* grunt         */ { "grunt", "grunt", 3, 0.16, 0.24, 0.45, 1.8, 5.0, 3.0, 1.6, 4.0, 5.0, 1.8, 1.0, 0.9, 3.5, 0.04, 0.2, 1.5, 0.08, 1.6, 0.9, -0.7, 1.2, 2.5, 10.0 },
    /* yellowtail    */ { "yellowtail", "yellowtail", 1, 0.25, 0.36, 0.8, 2.2, 5.0, 3.0, 1.8, 5.0, 5.0, 1.6, 0.8, 0.7, 5.0, 0.15, 0.5, 16.0, 0.08, 1.5, 0.9, -0.7, 1.2, 3.0, 14.0 },
    /* tang          */ { "tang", "tang", 4, 0.15, 0.24, 0.7, 2.0, 5.0, 3.0, 1.8, 5.0, 5.0, 1.0, 0.7, 0.9, 4.0, 0.03, 0.2, 14.0, 0.07, 1.6, 0.9, -0.7, 1.2, 2.0, 9.0 },
    /* wrasse        */ { "wrasse", "wrasse", 4, 0.07, 0.12, 1.3, 3.0, 7.0, 6.0, 2.0, 5.0, 5.0, 0.5, 0.6, 1.2, 2.5, 0.02, 0.1, 5.0, 0.1, 2.5, 1.0, -0.7, 1.2, 1.5, 9.0 },
    /* parrot        */ { "parrot", "parrot", 4, 0.3, 0.45, 0.55, 1.6, 4.0, 2.0, 2.2, 6.0, 4.0, 0.6, 0.5, 1.0, 4.5, 0.02, 0.1, 18.0, 0.05, 1.0, 0.6, -0.7, 1.2, 2.0, 12.0 },
    /* angel         */ { "angel", "angel", 5, 0.25, 0.35, 0.45, 1.4, 3.5, 2.0, 1.5, 4.0, 3.0, 0.8, 1.2, 1.0, 3.5, 0.04, 0.15, 3.0, 0.05, 1.0, 0.6, -0.7, 1.2, 5.0, 16.0 },
    /* grouper       */ { "grouper", "grouper", 6, 0.6, 0.85, 0.15, 1.2, 3.0, 1.5, 1.0, 2.0, 1.0, 0.0, 0.0, 0.8, 3.0, 0.0, 0.05, 2.5, 0.04, 0.6, 0.6, -0.7, 1.2, 5.0, 16.0 },
    /* barracuda     */ { "barracuda", "barracuda", 7, 1.0, 1.35, 0.15, 1.2, 3.0, 1.2, 1.0, 2.0, 1.0, 0.0, 0.0, 0.6, 3.5, 0.3, 0.6, 10.0, 0.035, 0.5, 0.8, -0.7, 1.2, 4.0, 16.0 },
    /* silverside    */ { "silverside", "silverside", 1, 0.06, 0.09, 1.6, 3.5, 9.0, 6.0, 1.8, 7.0, 7.0, 2.6, 1.4, 0.7, 4.5, 0.35, 0.8, 18.0, 0.1, 3.0, 1.1, -0.7, 1.2, 4.0, 20.0 },
    /* bait          */ { "bait", "silverside", 0, 0.06, 0.09, 1.8, 4.0, 10.0, 7.0, 2.0, 5.0, 5.0, 1.0, 0.8, 1.0, 3.0, 0.35, 0.75, 6.0, 0.1, 3.0, 1.1, -0.7, 1.2, 1.5, 20.0 },
    /* jack          */ { "jack", "jack", 8, 0.4, 0.6, 1.1, 2.6, 5.0, 3.0, 2.0, 5.0, 5.0, 1.4, 0.9, 0.9, 4.0, 0.25, 0.6, 20.0, 0.07, 1.6, 0.8, -0.7, 1.2, 6.0, 20.0 },
    /* eagleRay      */ { "eagleRay", "eagleRay", 9, 1.6, 2.0, 0.35, 0.9, 1.8, 0.8, 1.0, 2.0, 1.0, 0.0, 0.0, 0.8, 5.0, 0.25, 0.55, 30.0, 0.13, 0.45, 0.2, -0.7, 1.2, 6.0, 20.0 },
    /* stingray      */ { "stingray", "stingray", 10, 0.9, 1.3, 0.3, 0.8, 1.6, 0.8, 1.0, 2.0, 1.0, 0.0, 0.0, 0.8, 3.5, 0.0, 0.0, 14.0, 0.05, 0.9, 0.5, -0.7, 1.2, 2.5, 16.0 },
    /* turtle        */ { "turtle", "turtle", 11, 0.9, 1.1, 0.3, 0.8, 1.4, 0.6, 1.0, 2.0, 1.0, 0.0, 0.0, 0.7, 4.0, 0.15, 0.6, 25.0, 0.0, 0.3, 0.25, -0.25, 1.2, 3.0, 12.0 },
    /* tarpon        */ { "tarpon", "tarpon", 9, 1.3, 1.8, 0.3, 1.2, 3.0, 1.0, 1.5, 3.0, 2.0, 0.8, 0.5, 0.7, 5.0, 0.3, 0.7, 25.0, 0.04, 0.5, 0.7, -0.7, 1.2, 4.0, 14.0 },
    /* needlefish    */ { "needlefish", "needlefish", 12, 0.5, 0.8, 0.9, 2.5, 6.0, 3.0, 3.0, 4.0, 3.0, 1.0, 0.5, 0.9, 4.0, 0.1, 0.5, 25.0, 0.05, 1.2, 0.7, -0.12, 1.0, 1.8, 12.0 },
    /* mullet        */ { "mullet", "mullet", 13, 0.3, 0.4, 0.8, 2.2, 5.0, 3.0, 1.8, 5.0, 5.0, 1.5, 1.0, 0.8, 4.0, 0.3, 0.9, 14.0, 0.07, 1.5, 0.9, -0.25, 1.2, 1.8, 4.5 },
    /* fry           */ { "fry", "silverside", 14, 0.045, 0.065, 2.0, 4.0, 14.0, 9.0, 1.6, 8.0, 7.0, 2.4, 1.6, 0.9, 3.2, 0.3, 0.8, 6.0, 0.11, 3.5, 1.2, -0.2, 0.5, 0.5, 3.5 },
    /* pilot         */ { "pilot", "jack", 16, 0.25, 0.4, 1.2, 3.5, 7.0, 5.0, 2.0, 5.0, 5.0, 1.0, 0.8, 1.0, 2.0, 0.1, 0.5, 6.0, 0.07, 1.8, 0.9, -0.3, 2.0, 0.0, 1000000000.0 },
    /* juvenile      */ { "juvenile", "jack", 16, 0.1, 0.16, 1.5, 4.0, 9.0, 7.0, 2.0, 5.0, 5.0, 1.0, 0.8, 1.0, 1.5, 0.1, 0.5, 6.0, 0.1, 2.5, 1.0, -0.3, 2.0, 0.0, 1000000000.0 },
    /* remora        */ { "remora", "mullet", 17, 0.35, 0.55, 0.5, 3.0, 3.0, 3.0, 2.0, 5.0, 5.0, 1.0, 0.8, 1.0, 0.0, 0.1, 0.5, 6.0, 0.03, 0.8, 0.3, 5.0, 0.0, 0.0, 1000000000.0 },
    /* pierGrunt     */ { "pierGrunt", "grunt", 15, 0.16, 0.26, 0.45, 1.8, 5.0, 3.0, 1.6, 4.0, 5.0, 1.4, 0.9, 1.0, 3.5, 0.1, 0.5, 1.6, 0.08, 1.6, 0.9, -0.7, 1.2, 2.0, 6.0 },
    /* pierSnapper   */ { "pierSnapper", "yellowtail", 15, 0.25, 0.34, 0.6, 2.2, 5.0, 3.0, 1.8, 5.0, 5.0, 1.4, 0.8, 1.0, 4.5, 0.3, 0.8, 2.5, 0.08, 1.5, 0.9, -0.7, 1.2, 2.0, 6.0 },
    /* pierSergeant  */ { "pierSergeant", "sergeant", 15, 0.12, 0.17, 0.6, 2.0, 6.0, 4.0, 2.0, 5.0, 5.0, 0.6, 0.6, 1.0, 3.2, 0.3, 0.9, 1.2, 0.09, 2.0, 0.9, -0.7, 1.2, 2.0, 6.0 },
};
static const int BEHAVIOUR_COUNT = (int)(sizeof(BEHAVIOUR_TABLE) / sizeof(BEHAVIOUR_TABLE[0]));

    inline const Behaviour* behaviourByName( const char* name )
    {
        for ( int i = 0; i < BEHAVIOUR_COUNT; ++i )
            if ( std::strcmp( BEHAVIOUR_TABLE[ i ].name, name ) == 0 ) return &BEHAVIOUR_TABLE[ i ];
        return &BEHAVIOUR_TABLE[ 0 ];
    }

    struct GroupDef
    {
        const Behaviour* sp; int count; double x, z, r, band0, band1;
    };
    // a zone of Fish.js layout(): a circle, an optional water-depth band and optional anchors
    struct Zone
    {
        double x = 0, z = 0, r = 0;
        bool hasBand = false; double band0 = 0, band1 = 0;
        const std::vector<std::pair<double, double>>* anchors = nullptr;
    };

    struct Layout
    {
        reef::TerrainView terrain;
        const reef::ReefGen* rg = nullptr;
        ShoreField shore;
        Mulberry32 rng{ 23u };                 // FishSchools(seed = 23)
        std::vector<std::pair<double, double>> anchors; // Reef.anchors (the big coral heads)
        std::vector<std::pair<double, double>> homes;
        std::vector<GroupDef> groups;
        int n = 0;
        double cx = -78, cz = 58, radius = 68;  // WORLD.reef.center, WORLD.reef.radius + 10

        double heightAt( double x, double z ) const { return terrain.heightAt( x, z ); }
        double groundAt( double x, double z ) const { return rg->groundAt( x, z ); }
        double depthAt( double x, double z ) const { return -terrain.heightAt( x, z ); }

        // Deepest water where waves of the default swell may break at x, z: the reference's
        // breakDepth() from the shore field's direction * exposure.
        double breakDepth( double x, double z ) const
        {
            double e = 1;
            const double fi = ( x - shore.origin ) / shore.cellSize;
            const double fj = ( z - shore.origin ) / shore.cellSize;
            const int i = (int)std::floor( fi ), j = (int)std::floor( fj );
            if ( i >= 0 && j >= 0 && i < shore.res && j < shore.res )
            {
                const size_t k = (size_t)( j * shore.res + i ) * 4;
                e = std::min( 1.0, std::hypot( (double)shore.data[ k + 1 ], (double)shore.data[ k + 2 ] ) );
            }
            // the larger waves of a set (ShoreWaves: offshore amplitude 0.42 m, sets up to ~1.6x)
            const double A = 0.42 * 1.3 * e;
            return std::pow( A * 3.556 / 0.78, 0.8 );
        }

        // water deep enough for the species, clear of the breakers and of the reef framework
        bool fits( const Behaviour& sp, double band0, double band1, double x, double z ) const
        {
            const double d = depthAt( x, z );
            if ( d < band0 || d > band1 ) return false;
            if ( d < breakDepth( x, z ) + 0.3 ) return false;
            const double floorH = std::max( heightAt( x, z ), groundAt( x, z ) );
            return -floorH > sp.minDepth + 0.3;
        }

        // Picks a spot in a zone: an anchor (coral head) in the species' depth band, or anywhere in
        // the zone circle; far from the other homes of the same kind.
        bool pickSpot( const Behaviour& sp, const Zone& zone, bool anchored, double& ox, double& oz )
        {
            bool found = false;
            double bestScore = -std::numeric_limits<double>::infinity();
            double bx = 0, bz = 0;
            for ( int i = 0; i < 160; ++i )
            {
                double x, z;
                if ( anchored && zone.anchors && ! zone.anchors->empty() )
                {
                    const std::vector<std::pair<double, double>>& A = *zone.anchors;
                    const std::pair<double, double>& a = A[ (size_t)std::floor( rng.next() * A.size() ) ];
                    const double t = rng.next() * TAU, r = rng.next() * 2;
                    x = a.first + std::cos( t ) * r;
                    z = a.second + std::sin( t ) * r;
                }
                else
                {
                    const double t = rng.next() * TAU, r = std::sqrt( rng.next() ) * zone.r;
                    x = zone.x + std::cos( t ) * r;
                    z = zone.z + std::sin( t ) * r;
                }
                if ( ! fits( sp, zone.band0, zone.band1, x, z ) ) continue;
                double score = rng.next();
                for ( const auto& o : homes )
                {
                    const double d = std::hypot( o.first - x, o.second - z );
                    if ( d < 10 ) score -= ( 10 - d ) * 0.3;
                }
                if ( score > bestScore ) { bestScore = score; bx = x; bz = z; found = true; }
            }
            ox = bx; oz = bz;
            return found;
        }

        void addGroup( const Behaviour& sp, int count, double x, double z, double r, double b0, double b1 )
        {
            rng.next(); // the reference's Group constructor seed: mulberry32(floor(rng() * 1e9))
            n += count;
            GroupDef g; g.sp = &sp; g.count = count; g.x = x; g.z = z; g.r = r; g.band0 = b0; g.band1 = b1;
            groups.push_back( g );
        }

        bool place( const char* name, int count, const Zone& zoneIn, bool anchored = false )
        {
            const Behaviour* sp = behaviourByName( name );
            Zone z = zoneIn;
            if ( ! z.hasBand ) { z.hasBand = true; z.band0 = sp->band0; z.band1 = sp->band1; }
            double sx = 0, sz = 0;
            if ( ! pickSpot( *sp, z, anchored, sx, sz ) ) return false;
            homes.push_back( std::make_pair( sx, sz ) );
            addGroup( *sp, count, sx, sz, std::min( z.r, sp->homeRadius * 1.5 + 4 ), z.band0, z.band1 );
            return true;
        }

        // Points along the reef's seaward slope (10 - 15 m deep), ordered along it.
        std::vector<std::pair<double, double>> dropOff() const
        {
            std::vector<std::array<double, 3>> pts;
            for ( int a = 0; a < 64; ++a )
            {
                const double t = (double)a / 64 * TAU;
                const double dx = std::cos( t ), dz = std::sin( t );
                for ( double r = 10; r < radius * 1.4; r += 2 )
                {
                    const double x = cx + dx * r, z = cz + dz * r;
                    const double d = depthAt( x, z );
                    if ( d >= 11 )
                    {
                        if ( d < 18 ) pts.push_back( { x, z, t } );
                        break;
                    }
                }
            }
            std::stable_sort( pts.begin(), pts.end(), []( const std::array<double, 3>& a, const std::array<double, 3>& b ) { return a[ 2 ] < b[ 2 ]; } );
            std::vector<std::pair<double, double>> out;
            for ( const auto& p : pts ) out.push_back( std::make_pair( p[ 0 ], p[ 1 ] ) );
            return out;
        }

        void layout()
        {
            Zone reef; reef.x = cx; reef.z = cz; reef.r = radius * 0.75; reef.anchors = &anchors;
            const auto placeGroup = [&]( const char* name, int count, const Zone& z, bool anchored = false )
            { place( name, count, z, anchored ); };

            // ---- reef, by depth band
            { const int c[4] = { 14, 12, 10, 12 }; for ( int i = 0; i < 4; ++i ) placeGroup( "sergeant", c[ i ], reef, true ); }
            { const int c[6] = { 26, 22, 20, 24, 18, 22 }; for ( int i = 0; i < 6; ++i ) placeGroup( "chromis", c[ i ], reef, true ); }
            { const int c[5] = { 28, 22, 20, 16, 16 }; for ( int i = 0; i < 5; ++i ) placeGroup( "grunt", c[ i ], reef, true ); }
            { const int c[2] = { 16, 12 }; for ( int i = 0; i < 2; ++i ) placeGroup( "yellowtail", c[ i ], reef ); }
            { const int c[2] = { 18, 12 }; for ( int i = 0; i < 2; ++i ) placeGroup( "tang", c[ i ], reef ); }
            { const int c[4] = { 16, 12, 12, 14 }; for ( int i = 0; i < 4; ++i ) placeGroup( "wrasse", c[ i ], reef ); }
            { const int c[4] = { 4, 3, 3, 3 }; for ( int i = 0; i < 4; ++i ) placeGroup( "parrot", c[ i ], reef ); }
            for ( int i = 0; i < 3; ++i ) placeGroup( "angel", 2, reef, true );
            for ( int i = 0; i < 2; ++i ) placeGroup( "grouper", 1, reef, true );
            for ( int i = 0; i < 2; ++i ) placeGroup( "barracuda", 1, reef );
            { const int c[2] = { 150, 120 }; for ( int i = 0; i < 2; ++i ) placeGroup( "silverside", c[ i ], reef ); }

            // ---- the drop-off: the reef's deep seaward slope
            const std::vector<std::pair<double, double>> drop = dropOff();
            const double midX = drop.empty() ? reef.x : drop[ drop.size() / 2 ].first;
            const double midZ = drop.empty() ? ( reef.z + reef.r ) : drop[ drop.size() / 2 ].second;
            Zone dropZone; dropZone.x = midX; dropZone.z = midZ; dropZone.r = 30;
            Zone ballZone = dropZone; ballZone.r = 14;
            placeGroup( "bait", 900, ballZone );
            { const int c[2] = { 9, 6 }; for ( int i = 0; i < 2; ++i ) placeGroup( "jack", c[ i ], dropZone ); }
            placeGroup( "eagleRay", 1, dropZone );
            for ( int i = 0; i < 2; ++i )
            {
                Zone z = reef; z.r = radius; z.hasBand = true; z.band0 = 3; z.band1 = 12;
                placeGroup( "stingray", 1, z );
            }
            { Zone z = reef; z.r = radius; z.hasBand = true; z.band0 = 3; z.band1 = 10; placeGroup( "turtle", 1, z ); }

            // ---- the bay (east of the reef, south of the beach)
            Zone bayZone; bayZone.x = 45; bayZone.z = 70; bayZone.r = 45;
            { Zone z = bayZone; z.hasBand = true; z.band0 = 5; z.band1 = 14; placeGroup( "tarpon", 3, z ); }
            { Zone z; z.x = 55; z.z = 40; z.r = 20; z.hasBand = true; z.band0 = 3; z.band1 = 10; placeGroup( "jack", 5, z ); }
            { Zone z = bayZone; z.hasBand = true; z.band0 = 3; z.band1 = 9; placeGroup( "stingray", 1, z ); }
            { Zone z; z.x = 55 + 6; z.z = 40 - 4; z.r = 8; z.hasBand = true; z.band0 = 3; z.band1 = 8; placeGroup( "barracuda", 1, z ); }
            { const int c[3] = { 3, 2, 1 }; for ( int i = 0; i < 3; ++i )
              { Zone z; z.x = 30; z.z = 30; z.r = 60; z.hasBand = true; z.band0 = 2; z.band1 = 12; placeGroup( "needlefish", c[ i ], z ); } }
            { const int c[2] = { 9, 7 }; for ( int i = 0; i < 2; ++i )
              { Zone z; z.x = 20; z.z = 5; z.r = 70; placeGroup( "mullet", c[ i ], z ); } }
            // fry along the beach, just outside the breakers (or inside sheltered water)
            { const int fryC[5] = { 90, 70, 80, 60, 70 };
              const double fryX[5] = { -60, -10, 30, 110, 150 };
              for ( int i = 0; i < 5; ++i ) { Zone z; z.x = fryX[ i ]; z.z = 0; z.r = 30; placeGroup( "fry", fryC[ i ], z ); } }

            // snappers, grunts and sergeant majors around the pier piles (in water deep enough)
            const double Px = 55, PzStart = -64, PzEnd = 40, Pwidth = 2.6, PheadW = 14, PheadD = 7;
            std::vector<std::pair<double, double>> piles;
            const double off = Pwidth / 2 + 0.17;
            for ( double z = PzStart + 1.5; z < PzEnd - PheadD; z += 3 )
                for ( int si = 0; si < 2; ++si ) { const double s = ( si == 0 ) ? -1.0 : 1.0; piles.push_back( std::make_pair( Px + s * off, z ) ); }
            for ( int k = 0; k < 5; ++k )
            {
                const double zs[ 3 ] = { PzEnd - PheadD + 0.25, PzEnd - PheadD / 2.0, PzEnd - 0.25 };
                for ( int e = 0; e < 3; ++e )
                    piles.push_back( std::make_pair( Px - PheadW / 2 + 0.3 + k * ( PheadW - 0.6 ) / 4.0, zs[ e ] ) );
            }
            // the whale's escort, waiting until a whale is set (setWhale)
            addGroup( *behaviourByName( "pilot" ), 12, 0, 200, 5, 0, 1e9 );
            addGroup( *behaviourByName( "juvenile" ), 6, 0, 200, 5, 0, 1e9 );
            addGroup( *behaviourByName( "remora" ), 4, 0, 200, 5, 0, 1e9 );
            std::vector<std::pair<double, double>> wet;
            for ( const auto& p : piles ) if ( depthAt( p.first, p.second ) > 2.2 ) wet.push_back( p );
            Zone pierZone; pierZone.x = Px; pierZone.z = PzEnd - 8; pierZone.r = 18; pierZone.anchors = &wet;
            const char* pierNames[ 3 ] = { "pierGrunt", "pierSnapper", "pierSergeant" };
            const int pierCounts[ 3 ] = { 14, 10, 12 };
            for ( int i = 0; i < 3; ++i ) placeGroup( pierNames[ i ], pierCounts[ i ], pierZone, true );
        }
    };
} // namespace fish

// ---------------------------------------------------------------------------------------------
struct FishResult
{
    std::vector<unsigned char> bin;  // TWFISH01
    std::string groupsText;          // twfish_groups.txt
    int species = 0;
    int groups = 0;
    int individuals = 0;
    long vertices = 0, triangles = 0;  // diagnostics
    double genSeconds = 0;
};

// Generates the fish geometry + group layout from a terrain seed (7 = the reference's TerrainData(7)).
inline FishResult generateFish( int seed = 7 )
{
    using namespace fish;
    const auto t0 = std::chrono::high_resolution_clock::now();
    FishResult result;

    // ---- the reference's world: terrain, shore field, reef (floor height + coral-head anchors)
    TerrainGenerator tgen( seed );
    tgen.generate();
    reef::TerrainView tv;
    tv.heights = &tgen.heights; tv.seagrass = &tgen.seagrass;
    tv.res = RES; tv.texel = tgen.texel; tv.origin = tgen.origin;
    const ShoreField shore = computeShoreField( tv, 512 );

    reef::ReefGen rg( seed, tv );
    rg.buildKinds();
    rg.initFields();
    rg.placeLayers();
    rg.finishItems();

    // Reef.placeAnchors(): the 40 largest solid hard structures within 42 m of the reef centre
    Layout L;
    L.terrain = tv; L.rg = &rg; L.shore = shore;
    {
        const std::vector<reef::TypeDef>& TT = reef::typeTable();
        std::vector<const reef::ReefGen::Item*> big;
        for ( const auto& it : rg.items[ 0 ] )
            if ( TT[ (size_t)it.type ].solid && it.radius > 1.0
                 && std::hypot( it.x - rg.center.x, it.z - rg.center.z ) < 42 ) big.push_back( &it );
        std::stable_sort( big.begin(), big.end(),
            []( const reef::ReefGen::Item* a, const reef::ReefGen::Item* b ) { return a->radius > b->radius; } );
        for ( const reef::ReefGen::Item* it : big )
        {
            if ( L.anchors.size() >= 40 ) break;
            bool tooClose = false;
            for ( const auto& a : L.anchors )
                if ( std::hypot( a.first - it->x, a.second - it->z ) < 7 ) { tooClose = true; break; }
            if ( tooClose ) continue;
            L.anchors.push_back( std::make_pair( it->x, it->z ) );
        }
    }
    L.layout();

    // ---- models: the reference's buildModels() order (first appearance in the group list), 4 LODs
    std::vector<std::string> models;
    for ( const GroupDef& g : L.groups )
    {
        const std::string m( g.sp->model );
        if ( std::find( models.begin(), models.end(), m ) == models.end() ) models.push_back( m );
    }
    struct ModelGeo { std::string name; int sp; Geo geo[ 4 ]; };
    std::vector<ModelGeo> geoList;
    for ( const std::string& m : models )
    {
        ModelGeo mg;
        mg.name = m;
        mg.sp = speciesIndexByName( m );
        for ( int lod = 0; lod < 4; ++lod )
        {
            if ( m == "stingray" || m == "eagleRay" )
            {
                MeshData M;
                rayGeometry( M, ( lod == 0 ) ? 0 : 1, m == "eagleRay" );
                mg.geo[ lod ] = buildGeo( M );
            }
            else if ( m == "turtle" )
            {
                MeshData M;
                turtleGeometry( M, ( lod == 0 ) ? 0 : 1 );
                mg.geo[ lod ] = buildGeo( M );
            }
            else mg.geo[ lod ] = fishGeometry( SPECIES_TABLE[ mg.sp ], lod );
            exportGeo( mg.geo[ lod ], mg.sp );
        }
        geoList.push_back( mg );
    }

    // ---- twfish.bin (TWFISH01)
    const int nS = (int)geoList.size();
    const size_t speciesBytes = 24, lodBytes = 16, nameBytes = 16;
    const size_t headerBytes = 16 + (size_t)nS * speciesBytes + (size_t)nS * 4 * lodBytes;
    size_t cursor = headerBytes;
    for ( const ModelGeo& mg : geoList )
        for ( int lod = 0; lod < 4; ++lod )
        {
            const Geo& g = mg.geo[ lod ];
            cursor += (size_t)g.nv() * 13 * 4;
            cursor += (size_t)g.ni() * 4;
            result.vertices += g.nv();
            result.triangles += g.ni() / 3;
        }
    result.bin.assign( cursor, 0 );
    unsigned char* d = result.bin.data();
    std::memcpy( d, "TWFISH01", 8 );
    const auto wrU32 = [&]( size_t o, uint32_t v ) { std::memcpy( d + o, &v, 4 ); };
    const auto wrF32 = [&]( size_t o, float v ) { std::memcpy( d + o, &v, 4 ); };
    wrU32( 8, (uint32_t)nS );
    wrU32( 12, 0 );
    for ( int m = 0; m < nS; ++m )
    {
        const size_t o = 16 + (size_t)m * speciesBytes;
        std::memset( d + o, 0, nameBytes );
        std::memcpy( d + o, geoList[ (size_t)m ].name.c_str(), std::min( geoList[ (size_t)m ].name.size(), nameBytes ) );
    }
    size_t data = headerBytes;
    for ( int m = 0; m < nS; ++m )
        for ( int lod = 0; lod < 4; ++lod )
        {
            const Geo& g = geoList[ (size_t)m ].geo[ lod ];
            const size_t vo = data, io = vo + (size_t)g.nv() * 13 * 4;
            const size_t e = 16 + (size_t)nS * speciesBytes + ( (size_t)m * 4 + lod ) * lodBytes;
            wrU32( e, (uint32_t)g.nv() ); wrU32( e + 4, (uint32_t)g.ni() );
            wrU32( e + 8, (uint32_t)vo ); wrU32( e + 12, (uint32_t)io );
            for ( size_t i = 0; i < g.verts.size(); ++i ) wrF32( vo + i * 4, g.verts[ i ] );
            for ( size_t i = 0; i < g.ind.size(); ++i ) wrU32( io + i * 4, g.ind[ i ] );
            data = io + (size_t)g.ni() * 4;
        }

    // ---- twfish_groups.txt (reference frame: x east, z south)
    const auto f4 = []( double v )
    {
        char buf[ 64 ];
        std::snprintf( buf, sizeof( buf ), "%.4f", v );
        return std::string( buf );
    };
    std::string& out = result.groupsText;
    for ( const GroupDef& g : L.groups )
    {
        const Behaviour& sp = *g.sp;
        char head[ 64 ];
        std::snprintf( head, sizeof( head ), "%s %d ", sp.name, g.count );
        out += head;
        const double vals[ 27 ] = {
            g.x, g.z, g.r, g.band0, g.band1,
            sp.len0, sp.len1, sp.cruise, sp.maxSpeed, sp.burst, sp.accel,
            sp.sep, sp.nbr, sp.wSep, sp.wAli, sp.wCoh, sp.wGoal, sp.flee,
            sp.depth0, sp.depth1, sp.homeRadius, sp.amp, sp.freq0, sp.freq1, sp.ceiling, sp.minDepth
        };
        char modeBuf[ 16 ];
        std::snprintf( modeBuf, sizeof( modeBuf ), " %d ", sp.modeId );
        out += f4( vals[ 0 ] ); out += ' '; out += f4( vals[ 1 ] ); out += ' '; out += f4( vals[ 2 ] );
        out += ' '; out += f4( vals[ 3 ] ); out += ' '; out += f4( vals[ 4 ] );
        out += modeBuf;
        for ( int i = 5; i < 26; ++i ) { out += f4( vals[ i ] ); out += ' '; }
        out += sp.model;   // 30th field: the anatomy model (Fish.js sp.model), see the header
        out += '\n';
    }

    result.species = nS;
    result.groups = (int)L.groups.size();
    result.individuals = L.n;
    result.genSeconds = std::chrono::duration<double>( std::chrono::high_resolution_clock::now() - t0 ).count();
    return result;
}
} // namespace twGen

#endif

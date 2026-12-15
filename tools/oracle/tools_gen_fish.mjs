// tools_gen_fish.mjs -- headless bake of the reference's fish (Tidewater src/world/Fish.js)
// into the port's TWFISH01 geometry stream + the 62-group layout table.
//
//   node reference/tools_gen_fish.mjs        (from the reference checkout)
//   node tools/oracle/tools_gen_fish.mjs     (tracked copy, from the repository root)
//     -> build/ref/twfish.bin          TWFISH01 byte stream (the C++ port's reference)
//     -> build/ref/twfish_groups.txt   62 rows, 30 fields each (see below)
//
// This file is the tracked oracle copy of reference/tools_gen_fish.mjs (which lives in the
// git-ignored reference/ checkout). It reads reference/src/... and writes build/ref/..., i.e. the
// same inputs and outputs; keep the two files in sync (only the path constants below differ).
//
// WHAT RUNS
//   The reference JavaScript runs unmodified: TerrainData(7) -> computeShoreField() -> new Reef({
//   scene, terrain, shoreField }) -- the same construction src/App.js performs, so Reef builds the
//   real FishSchools with its own floorHeightAt / anchors / shoreField. Only the WebGPU objects are
//   replaced, through Node module loader hooks that map the GPU-only modules to CPU stubs
//   (ReefBatch, ReefMaterials, fish/FishMaterial, WhaleWater, engine/render/Frame, LODFade).
//   FishGeometry.js / FishSpecies.js / CreatureGeometry.js / Fish.js / Reef.js are the real files.
//
// WHAT IS WRITTEN
//   The reference model set is the one FishSchools.buildModels() builds: the unique species models
//   of the groups, in first-appearance order, 4 levels of detail each (rays and the turtle use
//   their LOD 0 and LOD 1 geometry for all four levels, exactly as buildModels does).
//
//   TWFISH01 (the layout fish.inc / twFishLoad reads byte for byte):
//     0    char[8] 'TWFISH01'
//     8    uint32  species count
//     12   uint32  reserved (0)
//     16   species records, 24 bytes each: char[16] name (NUL padded) + 8 reserved bytes
//     ...  LOD table, species_count * 4 entries of 16 bytes:
//            uint32 nv, uint32 ni, uint32 vertex byte offset, uint32 index byte offset
//          (both offsets are absolute from the start of the file)
//     ...  vertex blocks (nv * 13 floats) and index blocks (ni * uint32), species major, LOD minor
//
//   Vertex record (13 floats) = the port's fish.inc vertex layout, in the MODEL LOCAL frame
//   (+Y = body axis, head forward; +Z = up / dorsal; +X = lateral):
//     [0..2]  position xyz
//     [3..5]  normal xyz
//     [6..8]  baked counter-shaded skin colour (LINEAR-sRGB fractions 0..1: the reference runs
//             the upstream three.js Color with ColorManagement enabled, so new THREE.Color(hex)
//             linearizes the sRGB hex through SRGBToLinear, and the shader consumes those linear
//             values as-is -- the bake and gen/tw_gen_fish.h must agree on this)
//     [9..12] the reference's aData.xyzw: u along the fish, part id + 0.9 * jaw weight,
//             body: girth arc length / height fraction; fins: ray param t / ray coordinate;
//             eye: disc coordinates; rays: distance from the midline / side
//   The reference model frame is (x lateral, y up, z along the body with the snout at +0.5), so
//   the mapping is local = (x_ref, z_ref, y_ref). That is the frame fish.inc's twFishBuild uses:
//   it treats +Y as the body axis, +Z as up and rotates with yaw/pitch/roll about Z/X/Y.
//
//   twfish_groups.txt: one line per group, 30 whitespace-separated fields, reference frame
//   (x east, z south, y up; fish.inc negates x when it loads):
//     name count x z r bandMin bandMax mode lenMin lenMax cruise maxSpeed burst accel sep nbr
//     wSep wAli wCoh wGoal flee depthA depthB homeRadius amp freqA freqB ceiling minDepth model
//   'name' is the behaviour name (Fish.js sp.name, e.g. pilot / juvenile / remora / pierSnapper)
//   and the trailing 'model' is the anatomy model (sp.model, e.g. jack / mullet / yellowtail):
//   Fish.js:55-83 sets the two differently for the whale escort, the remoras and the pier
//   schools. fish.inc resolves the geometry by 'model' and keeps 'name' only as a label.
//   mode is an integer (the reference's sp.mode string, see MODE below); floats are printed with
//   4 decimals (~0.1 mm), which is the precision both this tool and gen/tw_gen_fish.h print.
import fs from 'node:fs';
import { register } from 'node:module';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { dirname, join } from 'node:path';

const HERE = dirname( fileURLToPath( import.meta.url ) );
const ROOT = join( HERE, '..', '..' );
const REF = join( ROOT, 'reference' );
const OUT_DIR = join( ROOT, 'build', 'ref' );
const SEED = 7;          // TerrainData(7): the port's terrain seed (gen/tw_gen_fish.h uses it too)
const SHORE_RES = 512;   // App.js computeShoreField resolution

// ---------------------------------------------------------------------------------------------
// GPU-only modules of the reference, replaced by CPU stubs (the fish layout and the geometry
// generators never call into them; the stubs only have to satisfy the constructor).
const STUBS = {
	'world/reef/ReefBatch.js': `
export class ReefBatch {
	constructor( name, kinds, o = {} ) {
		this.name = name; this.kinds = kinds; this.visibleInstances = 0; this.visibleTriangles = 0;
		this.mainOffsets = []; this.shadowOffsets = [];
		this.data = new Float32Array( ( o.maxInstances || 1 ) * 16 );
		this.mesh = { visible: true, castShadow: false, onBeforeRender: () => {} };
		this.fadeMesh = { visible: false };
	}
	upload() {} begin() {} add() {} addFade() {} commit() {} dispose() {}
	createMesh() { return { visible: true, onBeforeRender: () => {} }; }
	createFadeMesh() { return { visible: false }; }
}`,
	'world/reef/ReefMaterials.js': `
export const SURFACE = {};
export const packColor = ( c ) => 0;
export const aData = ''; export const VARYINGS = {}; export const V = {};
export const srgb = () => ''; export const rotateQ = () => ''; export const bumpNormal = () => '';
export const makeSurge = () => ( { module: null, call: () => '' } );
export const reefVertex = () => ''; export const reefCommonModule = {};
export const reefColors = () => [ '', '' ];
export function createReefView() { return { fields: { position: { value: { x: 0, y: 0, z: 0 } }, range: { value: 45 } } }; }
export function createReefMaterials() { return {}; }`,
	'world/fish/FishMaterial.js': `
// The skin colours are baked here from the reference's own surface() counter-shading, so the
// material module is not needed.
export function createSwimMaterial() { return {}; }
export function createPropMaterial() { return {}; }
export const fishModule = () => ( {} );
export const skinTable = () => ( {} );
export const FISH_SPECULAR = 'intended';`,
	'ocean/WhaleWater.js': `export class WhaleWater { update() {} }`,
	'engine/render/Frame.js': `
export const GRAVITY = 9.81;
export const FrameUniforms = { fields: { resolution: { value: { x: 1920, y: 1080 } } } };`,
	'materials/LODFade.js': `
export function bandFade( d, s, e ) {
	const t = ( d - s ) / Math.max( e - s, 1e-6 );
	return t <= 0 ? 0 : t >= 1 ? 1 : t * t * ( 3 - 2 * t );
}
export const lodFadeModule = {};`,
};
const HOOK_SRC = `
const STUBS = ${ JSON.stringify( STUBS ) };
export async function resolve( spec, ctx, next ) {
	const u = ctx.parentURL ? new URL( spec, ctx.parentURL ).href : spec;
	for ( const key of Object.keys( STUBS ) )
		if ( u.endsWith( '/' + key ) || u.endsWith( key ) )
			return { url: 'data:text/javascript,' + encodeURIComponent( STUBS[ key ] ), shortCircuit: true };
	return next( spec, ctx );
}`;
register( 'data:text/javascript,' + encodeURIComponent( HOOK_SRC ), import.meta.url );

const T0 = Date.now();
const THREE = await import( pathToFileURL( join( REF, 'src/engine/index.js' ) ).href );
const { TerrainData } = await import( pathToFileURL( join( REF, 'src/world/TerrainData.js' ) ).href );
const { computeShoreField } = await import( pathToFileURL( join( REF, 'src/world/ShoreField.js' ) ).href );
const { WORLD } = await import( pathToFileURL( join( REF, 'src/world/WorldLayout.js' ) ).href );
const { Reef } = await import( pathToFileURL( join( REF, 'src/world/Reef.js' ) ).href );
const { SPECIES, SKIN, PATTERN } = await import( pathToFileURL( join( REF, 'src/world/fish/FishSpecies.js' ) ).href );
const { PART } = await import( pathToFileURL( join( REF, 'src/world/fish/FishGeometry.js' ) ).href );

// ---------------------------------------------------------------------------------------------
// the reference run (App.js construction order)
const terrain = new TerrainData( SEED );
const shoreField = computeShoreField( terrain, { res: SHORE_RES, swellDir: [ WORLD.swellDir.x, WORLD.swellDir.y ] } );
const scene = new THREE.Group();
const reef = new Reef( { scene, terrain, shoreField } );
const fish = reef.fish;
const kinds = fish.batch.kinds; // { geometry, model, lod } per model-kind (buildModels order)

// ---------------------------------------------------------------------------------------------
// group table
// the reference's sp.mode string -> the integer the port stores (fish.inc keeps it for later use)
const MODE = [ 'bait', 'school', 'hover', 'mill', 'forage', 'pair', 'lurk', 'solo', 'patrol', 'cruise',
	'glide', 'turtle', 'surface', 'jumper', 'fry', 'pile', 'escort', 'remora' ];
const f4 = ( v ) => v.toFixed( 4 );

const groupLines = [];
const models = [];
for ( const g of fish.groups ) {
	const sp = g.sp;
	if ( ! models.includes( sp.model ) ) models.push( sp.model );
	const mode = MODE.indexOf( sp.mode );
	if ( mode < 0 ) throw new Error( 'unknown mode ' + sp.mode );
	groupLines.push( [
		sp.name, String( g.count ),
		f4( g.home.x ), f4( g.home.z ), f4( g.zone.r ),
		f4( g.zone.band[ 0 ] ), f4( g.zone.band[ 1 ] ), String( mode ),
		f4( sp.length[ 0 ] ), f4( sp.length[ 1 ] ),
		f4( sp.cruise ), f4( sp.max ), f4( sp.burst ), f4( sp.accel ),
		f4( sp.sep ), f4( sp.nbr ), f4( sp.wSep ), f4( sp.wAli ), f4( sp.wCoh ), f4( sp.wGoal ), f4( sp.flee ),
		f4( sp.depth[ 0 ] ), f4( sp.depth[ 1 ] ), f4( sp.homeRadius ), f4( sp.amp ),
		f4( sp.freq[ 0 ] ), f4( sp.freq[ 1 ] ), f4( sp.ceiling ), f4( sp.minDepth ),
		sp.model,
	].join( ' ' ) );
}

// ---------------------------------------------------------------------------------------------
// baked per-vertex skin colour: the reference's FishMaterial.surface() counter-shading, evaluated
// per vertex (the per-pixel markings/scale noise cannot be baked and is left out).
// rgb(hex) goes through the real three.js Color (ColorManagement enabled), so the SkinDef hex
// values are linearized with SRGBToLinear exactly as Color.setHex does.
const smoothstep = ( a, b, x ) => { const t = Math.min( 1, Math.max( 0, ( x - a ) / ( b - a ) ) ); return t * t * ( 3 - 2 * t ); };
const mix3 = ( a, b, t ) => [ a[ 0 ] + ( b[ 0 ] - a[ 0 ] ) * t, a[ 1 ] + ( b[ 1 ] - a[ 1 ] ) * t, a[ 2 ] + ( b[ 2 ] - a[ 2 ] ) * t ];
const scale3 = ( a, k ) => [ a[ 0 ] * k, a[ 1 ] * k, a[ 2 ] * k ];
const rgb = ( hex ) => { const c = new THREE.Color( hex ); return [ c.r, c.g, c.b ]; };

const SKINRGB = {};
for ( const name of Object.keys( SKIN ) ) {
	const K = SKIN[ name ];
	SKINRGB[ name ] = { back: rgb( K.back ), flank: rgb( K.flank ), belly: rgb( K.belly ), fin: rgb( K.fin ), edge: rgb( K.edge ) };
}

// FishMaterial.fishEyeCol (cloudy = 0): pupil, iris with radial streaks, dark rim
function eyeCol( r, ang, iris ) {
	const streak = Math.sin( ang * 26.0 ) * 0.5 + 0.5;
	const irisL = iris[ 0 ] * 0.3 + iris[ 1 ] * 0.59 + iris[ 2 ] * 0.11;
	const k = Math.min( 1.0, 0.36 / Math.max( irisL, 1e-3 ) ) * ( 0.6 + 0.45 * streak ) * ( smoothstep( 0.55, 0.72, r ) * 0.45 + 0.5 );
	let e = scale3( iris, k );
	const ring = smoothstep( 0.8, 0.97, r );
	e = mix3( e, [ 0.025, 0.025, 0.028 ], ring );
	e = mix3( e, [ 0.004, 0.005, 0.007 ], 1.0 - smoothstep( 0.5, 0.56, r ) );
	return e;
}

function skinColor( model, d ) {
	const S = SPECIES[ model ], C = SKINRGB[ model ];
	const part = Math.floor( d[ 1 ] + 0.01 );
	const h = d[ 3 ], t = d[ 2 ];
	const counterShade = () => {
		const tBack = smoothstep( 0.2, 0.75, h );
		const tBelly = 1.0 - smoothstep( - 0.7, - 0.1, h );
		return mix3( mix3( C.flank, C.back, tBack ), C.belly, tBelly );
	};
	if ( part === PART.EYE ) {
		const rr = Math.hypot( t, h );
		const ang = Math.atan2( h, t );
		let c = eyeCol( rr, ang, rgb( S.iris ) );
		c = mix3( c, scale3( C.flank, 0.6 ), smoothstep( 0.93, 1.0, rr ) );
		return c;
	}
	if ( part === PART.FINLET ) return C.fin;
	if ( part > 0.5 && part < 7.5 ) {
		let c = mix3( C.fin, C.edge, smoothstep( 0.4, 1.0, t ) );
		c = scale3( c, smoothstep( 0.0, 0.15, t ) * 0.2 + 0.8 );
		if ( part === PART.PECTORAL || part === PART.PELVIC ) c = scale3( c, 0.85 + 0.25 * smoothstep( 0.2, 1.0, t ) );
		return c;
	}
	if ( part === PART.DISC ) return h > 0 ? C.back : C.belly;
	if ( part === PART.WHIP ) return C.fin;
	if ( part === PART.CARAPACE ) return mix3( C.back, C.flank, 0.5 );
	if ( part === PART.SKIN ) return h > 1.5 ? C.belly : mix3( scale3( C.fin, 0.9 ), C.edge, 0.18 );
	if ( part === PART.FLIPPER ) return mix3( scale3( C.fin, 0.9 ), C.edge, 0.18 );
	return counterShade();
}

// ---------------------------------------------------------------------------------------------
// geometry: model-local frame (+Y body axis, +Z up, +X lateral); the skin colour per vertex
const speciesList = models.map( ( name ) => {
	const n = fish.groups.find( ( g ) => g.sp.model === name ).sp.name;
	return { model: name, skin: n, lods: [] };
} );
for ( let m = 0; m < models.length; m ++ ) {
	for ( let lod = 0; lod < 4; lod ++ ) {
		const kind = kinds[ m * 4 + lod ];
		if ( ! kind || kind.model !== models[ m ] || kind.lod !== lod )
			throw new Error( 'kind order mismatch at ' + models[ m ] + ' lod ' + lod );
		const g = kind.geometry;
		const pos = g.attributes.position.array, nrm = g.attributes.normal.array;
		const dat = g.attributes.aData.array, idx = g.index.array;
		const nv = pos.length / 3, ni = idx.length;
		const verts = new Float32Array( nv * 13 );
		for ( let v = 0; v < nv; v ++ ) {
			const d = [ dat[ v * 4 ], dat[ v * 4 + 1 ], dat[ v * 4 + 2 ], dat[ v * 4 + 3 ] ];
			const col = skinColor( models[ m ], d );
			const o = v * 13;
			verts[ o ] = pos[ v * 3 ]; verts[ o + 1 ] = pos[ v * 3 + 2 ]; verts[ o + 2 ] = pos[ v * 3 + 1 ];
			verts[ o + 3 ] = nrm[ v * 3 ]; verts[ o + 4 ] = nrm[ v * 3 + 2 ]; verts[ o + 5 ] = nrm[ v * 3 + 1 ];
			verts[ o + 6 ] = col[ 0 ]; verts[ o + 7 ] = col[ 1 ]; verts[ o + 8 ] = col[ 2 ];
			verts[ o + 9 ] = d[ 0 ]; verts[ o + 10 ] = d[ 1 ]; verts[ o + 11 ] = d[ 2 ]; verts[ o + 12 ] = d[ 3 ];
		}
		speciesList[ m ].lods.push( { nv, ni, verts, idx } );
	}
}

// ---------------------------------------------------------------------------------------------
// write TWFISH01
const nS = speciesList.length;
const nameBytes = 16, speciesBytes = 24, lodBytes = 16;
const headerBytes = 16 + nS * speciesBytes + nS * 4 * lodBytes;
let cursor = headerBytes;
for ( const s of speciesList ) for ( const l of s.lods ) {
	cursor += l.nv * 13 * 4;
	cursor += l.ni * 4;
}
const bin = Buffer.alloc( cursor );
bin.write( 'TWFISH01', 0, 'ascii' );
bin.writeUInt32LE( nS, 8 );
bin.writeUInt32LE( 0, 12 );
for ( let m = 0; m < nS; m ++ ) {
	const o = 16 + m * speciesBytes;
	bin.write( speciesList[ m ].model.slice( 0, nameBytes ), o, 'ascii' );
}
let data = headerBytes;
for ( let m = 0; m < nS; m ++ ) {
	const s = speciesList[ m ];
	for ( let lod = 0; lod < 4; lod ++ ) {
		const l = s.lods[ lod ];
		const vo = data, io = vo + l.nv * 13 * 4;
		const e = 16 + nS * speciesBytes + ( m * 4 + lod ) * lodBytes;
		bin.writeUInt32LE( l.nv, e );
		bin.writeUInt32LE( l.ni, e + 4 );
		bin.writeUInt32LE( vo, e + 8 );
		bin.writeUInt32LE( io, e + 12 );
		for ( let i = 0; i < l.nv * 13; i ++ ) bin.writeFloatLE( l.verts[ i ], vo + i * 4 );
		for ( let i = 0; i < l.ni; i ++ ) bin.writeUInt32LE( l.idx[ i ], io + i * 4 );
		data = io + l.ni * 4;
	}
}
if ( data !== cursor ) throw new Error( 'size mismatch' );

fs.mkdirSync( OUT_DIR, { recursive: true } );
fs.writeFileSync( join( OUT_DIR, 'twfish.bin' ), bin );
fs.writeFileSync( join( OUT_DIR, 'twfish_groups.txt' ), groupLines.join( '\n' ) + '\n' );

// ---------------------------------------------------------------------------------------------
// report
let individuals = 0;
for ( const g of fish.groups ) individuals += g.count;
console.log( 'twfish.bin: ' + nS + ' species, ' + ( bin.length / 1048576 ).toFixed( 3 ) + ' MB, ' +
	( headerBytes / 1024 ).toFixed( 1 ) + ' KB header' );
console.log( 'species      ' + [ 'LOD0', 'LOD1', 'LOD2', 'LOD3' ].map( ( l ) => ( l + ' verts/tris' ).padStart( 17 ) ).join( '' ) );
for ( let m = 0; m < nS; m ++ ) {
	const s = speciesList[ m ];
	let row = ( '  ' + s.model ).padEnd( 13 );
	for ( let lod = 0; lod < 4; lod ++ ) row += ( s.lods[ lod ].nv + '/' + ( s.lods[ lod ].ni / 3 ) ).padStart( 17 );
	console.log( row );
}
let totalV = 0, totalT = 0;
for ( const s of speciesList ) for ( const l of s.lods ) { totalV += l.nv; totalT += l.ni / 3; }
console.log( 'geometry: ' + totalV + ' vertices, ' + totalT + ' triangles over ' + ( nS * 4 ) + ' models' );
console.log( 'groups: ' + fish.groups.length + ', individuals: ' + individuals );
console.log( 'wrote ' + join( OUT_DIR, 'twfish.bin' ) );
console.log( 'wrote ' + join( OUT_DIR, 'twfish_groups.txt' ) );
console.log( 'elapsed ' + ( Date.now() - T0 ) + ' ms' );

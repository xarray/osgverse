#!/usr/bin/env node
// Bake the reference Tidewater village PBR texture sets (14 maps) into raw RGBA8 files.
//
// The maps are not authored images: the reference generates them on the GPU at startup with two
// WGSL compute kernels per set (reference/src/world/village/TextureBaker.js, `VillageTextures`).
// This tool imports that exact class, runs it on the Node Dawn WebGPU build (`webgpu` npm package,
// the same way reference/test/headless.mjs does), reads every texture back with the reference's own
// `readTexture` (reference/src/engine/gpu/Readback.js) and writes the bytes out unchanged.
//
//   node tools/assets/bake_village_maps.mjs                 # bake all 14 maps + manifest + previews
//   node tools/assets/bake_village_maps.mjs --check         # verify raw files against the manifest
//   node tools/assets/bake_village_maps.mjs --only woodA,woodN --out tmp/m1/village/test
//   node tools/assets/bake_village_maps.mjs --no-preview    # skip PNG previews (tmp/m1/village/previews)
//
// Requirements: `cd reference && npm install` (only `webgpu` is needed; vite is unused here).
// Node >= 22 (imports the reference ES modules directly). A WebGPU-capable GPU/driver is needed
// for --check too? No: --check is pure file I/O + SHA-256 and does not touch WebGPU.
//
// Output (default): osgverse/applications/tidewater_demo/assets/village/vlg_<map>_<w>x<h>.raw
//   e.g. vlg_woodA_1024x1024.raw, vlg_roofA_512x1024.raw
// Manifest: tools/assets/village_maps.manifest.json (tracked, small) + a copy next to the raws.
//
// Data layout (see the reference's TextureBaker.js header + SETS):
//   * RGBA8 unorm, 4 bytes/texel, tightly packed rows, no padding, row-major, mip 0 only.
//   * Texel (px, py) holds tile coordinate X=(px+0.5)/w, Y=(py+0.5)/h. readTexture returns rows in
//     py = 0..h-1 order, so raw row 0 is tile Y ~ 0. Upload as-is (GL: row 0 = v 0) and sample with
//     uv = (X, Y): NO vertical flip. (The reference stores the values as linear radiance in an
//     rgba8unorm texture; they are NOT sRGB-encoded. Use GL_RGBA8, not GL_SRGB8_ALPHA8.)
//   * A = albedo/mask map (or packed mask map), NRA = RG normal.xy*0.5+0.5, B roughness, A AO;
//     rope/net pack R/G/BA differently (see CHANNELS below).
//   * The reference mipmaps all final maps with a box filter (Mipmaps.js); this tool exports mip 0
//     only and verifies (see manifest `mipChain` + `--check`) that mips 1.. are exact 2x2 box
//     averages of the previous level, so `glGenerateMipmap(GL_TEXTURE_2D)` reproduces the chain.
//     Set mips: repeat wrap, trilinear min/mag + 8x anisotropic (smpAnisoRepeat).
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { deflateSync } from 'node:zlib';

const HERE = dirname(fileURLToPath(import.meta.url));
const ROOT = resolve(HERE, '../..');
const REF = join(ROOT, 'reference');
const DEFAULT_OUT = join(ROOT, 'osgverse/applications/tidewater_demo/assets/village');
const DEFAULT_MANIFEST = join(ROOT, 'tools/assets/village_maps.manifest.json');
const DEFAULT_PREVIEW = join(ROOT, 'tmp/m1/village/previews');

// ---- the 14 maps, in the reference's SETS order (TextureBaker.js:574-584) ----------------------
// channels: semantic of the 4 RGBA bytes, from the reference's header comment + generator code.
const MAPS = [
	{ name: 'woodA', w: 1024, h: 1024, set: 'wood', tile: [ 2.0, 1.0 ], kind: 'albedo',
		channels: 'R,G,B = linear albedo (weathered timber); A = paint-chip field (thresholded in shader)' },
	{ name: 'woodN', w: 1024, h: 1024, set: 'wood', tile: [ 2.0, 1.0 ], kind: 'nra',
		channels: 'RG = tangent normal xy (z reconstructed); B = roughness; A = AO' },
	{ name: 'paintN', w: 512, h: 512, set: 'paint', tile: [ 1.0, 0.5 ], kind: 'nra',
		channels: 'RG = normal xy (brush strokes, crazing); B = roughness; A = AO' },
	{ name: 'roofA', w: 512, h: 1024, set: 'roof', tile: [ 0.84, 1.68 ], kind: 'mask',
		channels: 'R = rust field; G = rust hue; B = fade; A = grime (all 0..1 masks; no albedo)' },
	{ name: 'roofN', w: 512, h: 1024, set: 'roof', tile: [ 0.84, 1.68 ], kind: 'nra',
		channels: 'RG = normal xy (ribs, screws, dents); B = roughness; A = AO' },
	{ name: 'thatchA', w: 1024, h: 1024, set: 'thatch', tile: [ 1.0, 1.0 ], kind: 'albedo',
		channels: 'R,G,B = linear albedo (palm fronds); A = tip mask' },
	{ name: 'thatchN', w: 1024, h: 1024, set: 'thatch', tile: [ 1.0, 1.0 ], kind: 'nra',
		channels: 'RG = normal xy; B = roughness; A = AO' },
	{ name: 'stoneA', w: 1024, h: 1024, set: 'stone', tile: [ 2.0, 2.0 ], kind: 'albedo',
		channels: 'R,G,B = linear albedo (rubble/limestone); A = plaster-survival field' },
	{ name: 'stoneN', w: 1024, h: 1024, set: 'stone', tile: [ 2.0, 2.0 ], kind: 'nra',
		channels: 'RG = normal xy; B = roughness; A = AO' },
	{ name: 'hardA', w: 512, h: 512, set: 'hard', tile: [ 1.0, 1.0 ], kind: 'mask',
		channels: 'R = rust field; G = scratch mask; B = grime; A = 0 (no albedo; tint comes from vertex)' },
	{ name: 'hardN', w: 512, h: 512, set: 'hard', tile: [ 1.0, 1.0 ], kind: 'nra',
		channels: 'RG = normal xy (pits, scratches, rust bump); B = roughness; A = AO' },
	{ name: 'grime', w: 512, h: 512, set: 'grime', tile: [ 2.0, 2.0 ], kind: 'mask',
		channels: 'R = streaks; G = salt; B = spots/barnacles/mildew; A = macro variation' },
	{ name: 'rope', w: 256, h: 256, set: 'rope', tile: null, kind: 'rope',
		channels: 'R = shade/luminance; G = AO; B,A = normal xy*0.5+0.5 (strand twist; z reconstructed)' },
	{ name: 'net', w: 256, h: 256, set: 'net', tile: null, kind: 'net',
		channels: 'R = alpha/coverage; G = shade; B,A = normal xy*0.5+0.5 (knots/strands; z reconstructed)' },
];
const BY_NAME = new Map( MAPS.map( ( m ) => [ m.name, m ] ) );
const FILE_NAME = ( m ) => `vlg_${ m.name }_${ m.w }x${ m.h }.raw`;

// ---- CLI ---------------------------------------------------------------------------------------
function parseArgs( argv ) {

	const o = { out: DEFAULT_OUT, manifest: DEFAULT_MANIFEST, preview: DEFAULT_PREVIEW, check: false,
		only: null, previews: true, verifyMips: true, quiet: false };
	for ( let i = 0; i < argv.length; i ++ ) {

		const a = argv[ i ];
		if ( a === '--check' ) o.check = true;
		else if ( a === '--no-preview' ) o.previews = false;
		else if ( a === '--no-mip-check' ) o.verifyMips = false;
		else if ( a === '--quiet' ) o.quiet = true;
		else if ( a === '--out' ) o.out = resolve( argv[ ++ i ] );
		else if ( a === '--manifest' ) o.manifest = resolve( argv[ ++ i ] );
		else if ( a === '--preview' ) o.preview = resolve( argv[ ++ i ] );
		else if ( a === '--only' ) o.only = argv[ ++ i ].split( ',' ).map( ( s ) => s.trim() ).filter( Boolean );
		else if ( a === '--help' || a === '-h' ) { o.help = true; }
		else { console.error( `unknown argument: ${ a } (try --help)` ); process.exit( 2 ); }

	}
	return o;

}

const sha256 = ( buf ) => createHash( 'sha256' ).update( buf ).digest( 'hex' );
const rel = ( p ) => relative( ROOT, p ).replaceAll( '\\', '/' );

// ---- preview PNGs (own tiny encoder so --check needs no reference import) ----------------------
function writePNG( path, width, height, rgba ) {

	const crcTable = new Int32Array( 256 ).map( ( _, n ) => {

		let c = n;
		for ( let k = 0; k < 8; k ++ ) c = c & 1 ? 0xedb88320 ^ ( c >>> 1 ) : c >>> 1;
		return c;

	} );
	const crc = ( buf ) => {

		let c = - 1;
		for ( const b of buf ) c = crcTable[ ( c ^ b ) & 255 ] ^ ( c >>> 8 );
		return ( c ^ - 1 ) >>> 0;

	};
	const chunk = ( type, data ) => {

		const out = Buffer.alloc( 12 + data.length );
		out.writeUInt32BE( data.length, 0 );
		out.write( type, 4, 'ascii' );
		data.copy( out, 8 );
		out.writeUInt32BE( crc( out.subarray( 4, 8 + data.length ) ), 8 + data.length );
		return out;

	};
	// simple per-row PNG filter 0 is fine for previews; zlib raw is the data
	const raw = Buffer.alloc( ( width * 4 + 1 ) * height );
	for ( let y = 0; y < height; y ++ ) {

		raw[ y * ( width * 4 + 1 ) ] = 0;
		Buffer.from( rgba.buffer, rgba.byteOffset + y * width * 4, width * 4 ).copy( raw, y * ( width * 4 + 1 ) + 1 );

	}
	const ihdr = Buffer.alloc( 13 );
	ihdr.writeUInt32BE( width, 0 );
	ihdr.writeUInt32BE( height, 4 );
	ihdr[ 8 ] = 8; ihdr[ 9 ] = 6;
	writeFileSync( path, Buffer.concat( [ Buffer.from( [ 137, 80, 78, 71, 13, 10, 26, 10 ] ), chunk( 'IHDR', ihdr ), chunk( 'IDAT', deflateSync( raw ) ), chunk( 'IEND', Buffer.alloc( 0 ) ) ] ) );

}

// ---- --check -----------------------------------------------------------------------------------
function runCheck( o ) {

	if ( ! existsSync( o.manifest ) ) {

		console.error( `[check] manifest not found: ${ rel( o.manifest ) } (run the bake first)` );
		process.exit( 1 );

	}
	const manifest = JSON.parse( readFileSync( o.manifest, 'utf8' ) );
	const entries = manifest.files.filter( ( f ) => ! o.only || o.only.includes( f.name ) );
	if ( ! entries.length ) { console.error( '[check] no matching manifest entries' ); process.exit( 1 ); }
	let bad = 0;
	let total = 0;
	for ( const f of entries ) {

		total ++;
		const full = join( o.out, f.file );
		if ( ! existsSync( full ) ) { console.error( `[check] MISSING ${ f.file } in ${ rel( o.out ) }` ); bad ++; continue; }
		const buf = readFileSync( full );
		const issues = [];
		if ( buf.length !== f.bytes ) issues.push( `size ${ buf.length } != ${ f.bytes }` );
		if ( buf.length !== f.width * f.height * 4 ) issues.push( `size != ${ f.width }*${ f.height }*4` );
		const sha = sha256( buf );
		if ( sha !== f.sha256 ) issues.push( `sha256 ${ sha.slice( 0, 16 ) }... != ${ f.sha256.slice( 0, 16 ) }...` );
		if ( issues.length ) { console.error( `[check] FAIL ${ f.file }: ${ issues.join( '; ' ) }` ); bad ++; }
		else if ( ! o.quiet ) console.log( `[check] ok   ${ f.file }  ${ f.width }x${ f.height }  ${ f.bytes } B  sha256 ${ sha.slice( 0, 12 ) }...` );

	}
	if ( bad ) { console.error( `[check] ${ bad }/${ total } map(s) failed against ${ rel( o.manifest ) }` ); process.exit( 1 ); }
	console.log( `[check] ${ total }/${ total } maps verified against ${ rel( o.manifest ) } (size + sha256)` );

}

// ---- statistics + tiling seam sanity -----------------------------------------------------------
function statsOf( rgba, w, h ) {

	const min = [ 255, 255, 255, 255 ], max = [ 0, 0, 0, 0 ];
	const sum = [ 0, 0, 0, 0 ];
	const n = w * h;
	for ( let i = 0; i < n * 4; i += 4 ) {

		for ( let c = 0; c < 4; c ++ ) {

			const v = rgba[ i + c ];
			if ( v < min[ c ] ) min[ c ] = v;
			if ( v > max[ c ] ) max[ c ] = v;
			sum[ c ] += v;

		}

	}
	const rnd = ( x ) => Math.round( x * 1000 ) / 1000;
	return {
		channelMin: min,
		channelMax: max,
		channelMean: sum.map( ( s ) => rnd( s / n / 255 ) ),
	};

}

// ratio of the wrap seam difference to the average interior neighbour difference (per channel).
// ~1 means the map tiles seamlessly (the seam looks like any other row/column pair).
function seamRatio( rgba, w, h ) {

	const out = { h: [], v: [] };
	for ( let c = 0; c < 4; c ++ ) {

		let seamH = 0, innerH = 0, seamV = 0, innerV = 0;
		for ( let y = 0; y < h; y ++ ) {

			seamH += Math.abs( rgba[ ( y * w + w - 1 ) * 4 + c ] - rgba[ ( y * w + 0 ) * 4 + c ] );
			for ( let x = 1; x < w; x ++ ) innerH += Math.abs( rgba[ ( y * w + x ) * 4 + c ] - rgba[ ( y * w + x - 1 ) * 4 + c ] );

		}
		for ( let x = 0; x < w; x ++ ) {

			seamV += Math.abs( rgba[ ( ( h - 1 ) * w + x ) * 4 + c ] - rgba[ ( 0 * w + x ) * 4 + c ] );
			for ( let y = 1; y < h; y ++ ) innerV += Math.abs( rgba[ ( y * w + x ) * 4 + c ] - rgba[ ( ( y - 1 ) * w + x ) * 4 + c ] );

		}
		const r = ( a, b ) => Math.round( ( a / h ) / ( b / ( h * ( w - 1 ) ) ) * 1000 ) / 1000;
		out.h.push( r( seamH, innerH ) );
		out.v.push( r( seamV, innerV ) );

	}
	return out;

}

// expected box-filtered mip (2x2 average of the previous level); RGBA8 render target output
function boxDown( prev, w, h ) {

	const w2 = Math.max( 1, w >> 1 ), h2 = Math.max( 1, h >> 1 );
	const out = new Uint8Array( w2 * h2 * 4 );
	for ( let y = 0; y < h2; y ++ ) for ( let x = 0; x < w2; x ++ ) {

		// non-square maps: the smaller axis clamps at 1 while the larger one keeps halving
		const x0 = Math.min( w - 1, Math.floor( x * w / w2 ) ), x1 = Math.min( w, Math.floor( ( x + 1 ) * w / w2 ) );
		const y0 = Math.min( h - 1, Math.floor( y * h / h2 ) ), y1 = Math.min( h, Math.floor( ( y + 1 ) * h / h2 ) );
		let r = 0, g = 0, b = 0, a = 0, n = 0;
		for ( let yy = y0; yy < Math.max( y0 + 1, y1 ); yy ++ ) for ( let xx = x0; xx < Math.max( x0 + 1, x1 ); xx ++ ) {

			const i = ( yy * w + xx ) * 4;
			r += prev[ i ]; g += prev[ i + 1 ]; b += prev[ i + 2 ]; a += prev[ i + 3 ]; n ++;

		}
		const o = ( y * w2 + x ) * 4;
		// GPU unorm8 write rounds to nearest; allow the 0.5 tie to go either way
		out[ o ] = Math.round( r / n ); out[ o + 1 ] = Math.round( g / n ); out[ o + 2 ] = Math.round( b / n ); out[ o + 3 ] = Math.round( a / n );

	}
	return out;

}

function compareBytes( a, b ) {

	let max = 0;
	let sum = 0;
	const n = Math.min( a.length, b.length );
	for ( let i = 0; i < n; i ++ ) {

		const d = Math.abs( a[ i ] - b[ i ] );
		if ( d > max ) max = d;
		sum += d;

	}
	return { max, mean: Math.round( ( sum / n ) * 10000 ) / 10000, differing: a.length !== b.length };

}

// ---- the GPU bake ------------------------------------------------------------------------------
async function runBake( o ) {

	const gpuPkg = join( REF, 'node_modules/webgpu/package.json' );
	if ( ! existsSync( gpuPkg ) ) {

		console.error( `[bake] reference/node_modules/webgpu is missing. Run:  cd reference && npm install` );
		process.exit( 1 );

	}
	// reference/test/headless.mjs installs navigator.gpu from the `webgpu` package and returns writePNG
	await import( pathToFileURL( join( REF, 'test/headless.mjs' ) ).href );
	const { GPU } = await import( pathToFileURL( join( REF, 'src/engine/gpu/GPU.js' ) ).href );
	const { Texture } = await import( pathToFileURL( join( REF, 'src/engine/gpu/Texture.js' ) ).href );
	const { VillageTextures } = await import( pathToFileURL( join( REF, 'src/world/village/TextureBaker.js' ) ).href );
	const { readTexture } = await import( pathToFileURL( join( REF, 'src/engine/gpu/Readback.js' ) ).href );
	// Frame.js registers the `frame` uniform block with the shader composer (TextureBaker imports the
	// engine's Shader/Compute stack, so group 0 expects it to exist even though the bake never reads it)
	await import( pathToFileURL( join( REF, 'src/engine/render/Frame.js' ) ).href );

	const t0 = performance.now();
	await GPU.init( { headless: true } );
	const adapter = GPU.adapter;
	const gpuInfo = adapter && adapter.info ? {
		vendor: adapter.info.vendor, architecture: adapter.info.architecture,
		device: adapter.info.device, description: adapter.info.description,
	} : null;
	if ( ! o.quiet ) console.log( `[bake] WebGPU adapter: ${ JSON.stringify( gpuInfo ) }` );

	const errors = [];
	if ( GPU.device.addEventListener ) GPU.device.addEventListener( 'uncapturederror', ( e ) => {

		errors.push( e.error && e.error.message ? e.error.message : String( e ) );
		console.error( '[bake] WebGPU uncaptured error:', errors[ errors.length - 1 ] );

	} );

	// TextureBaker's finalTexture() creates its RGBA8 maps with usage [sample, storage, copyDst] and
	// the reference only ever samples them, so copyTextureToBuffer (the reference's own readTexture)
	// is rejected with "usage doesn't include CopySrc". Add COPY_SRC to the Texture.usage getter for
	// this process only; it changes no baked texel and no shader, it just lets the readback stage
	// copy the already-baked maps out.
	const usageDesc = Object.getOwnPropertyDescriptor( Texture.prototype, 'usage' );
	if ( ! usageDesc || typeof usageDesc.get !== 'function' ) throw new Error( 'Texture.usage getter not found (reference changed?)' );
	Object.defineProperty( Texture.prototype, 'usage', {
		configurable: true,
		get() { return usageDesc.get.call( this ) | GPUTextureUsage.COPY_SRC; },
	} );

	const vt = new VillageTextures();
	vt.bake();
	GPU.submit();
	await GPU.device.queue.onSubmittedWorkDone();
	await new Promise( ( r ) => setTimeout( r, 0 ) );
	if ( errors.length ) { console.error( `[bake] ${ errors.length } WebGPU error(s) during bake; aborting` ); process.exit( 1 ); }

	const names = Object.keys( vt.textures );
	const expected = MAPS.map( ( m ) => m.name );
	const missing = expected.filter( ( n ) => ! names.includes( n ) );
	if ( missing.length ) { console.error( `[bake] reference did not produce: ${ missing.join( ', ' ) } (got ${ names.join( ', ' ) })` ); process.exit( 1 ); }
	if ( ! o.quiet ) console.log( `[bake] VillageTextures.bake(): ${ vt.bakeMs.toFixed( 1 ) } ms CPU record, ${ names.length } maps, ${ ( vt.bytes / 1048576 ).toFixed( 1 ) } MiB with mips` );

	mkdirSync( o.out, { recursive: true } );

	// read every map + verify the mip chain against an exact 2x2 box filter
	const results = [];
	for ( const m of MAPS ) {

		if ( o.only && ! o.only.includes( m.name ) ) continue;
		const tex = vt.textures[ m.name ];
		const base = await readTexture( tex, { mip: 0 } );
		const rgba = new Uint8Array( base.data );
		if ( base.width !== m.w || base.height !== m.h ) {

			console.error( `[bake] ${ m.name }: reference size ${ base.width }x${ base.height } != expected ${ m.w }x${ m.h }` );
			process.exit( 1 );

		}
		if ( rgba.length !== m.w * m.h * 4 ) { console.error( `[bake] ${ m.name }: short read ${ rgba.length }` ); process.exit( 1 ); }
		// readback must be reproducible
		const again = new Uint8Array( ( await readTexture( tex, { mip: 0 } ) ).data );
		const reread = compareBytes( rgba, again );
		if ( reread.max !== 0 ) { console.error( `[bake] ${ m.name }: readback not reproducible (max diff ${ reread.max })` ); process.exit( 1 ); }

		let mipCheck = null;
		if ( o.verifyMips && tex.mipLevelCount > 1 ) {

			// reference mip chain vs exact 2x2 box of the previous level
			let prev = rgba, pw = m.w, ph = m.h;
			let worst = 0, worstMean = 0, levels = 0;
			for ( let lvl = 1; lvl < tex.mipLevelCount; lvl ++ ) {

				const got = new Uint8Array( ( await readTexture( tex, { mip: lvl } ) ).data );
				const want = boxDown( prev, pw, ph );
				const c = compareBytes( got, want );
				if ( c.differing ) { console.error( `[bake] ${ m.name } mip ${ lvl }: size ${ got.length } != ${ want.length }` ); process.exit( 1 ); }
				worst = Math.max( worst, c.max );
				worstMean = Math.max( worstMean, c.mean );
				levels ++;
				prev = got; pw = Math.max( 1, pw >> 1 ); ph = Math.max( 1, ph >> 1 );

			}
			mipCheck = { levels, boxFilterMaxAbsDiff: worst, boxFilterMaxMeanAbsDiff: worstMean };

		}

		const file = FILE_NAME( m );
		const entry = {
			name: m.name,
			file,
			width: m.w,
			height: m.h,
			bytes: rgba.length,
			format: 'rgba8unorm',
			bytesPerTexel: 4,
			sha256: sha256( rgba ),
			kind: m.kind,
			channels: m.channels,
			tileMetres: m.tile,
			referenceSet: m.set,
			mipChain: mipCheck,
			stats: statsOf( rgba, m.w, m.h ),
			seamRatio: seamRatio( rgba, m.w, m.h ),
		};
		results.push( { entry, rgba, m } );
		if ( ! o.quiet ) {

			const s = entry.stats;
			console.log( `[bake] ${ file.padEnd( 30 ) } ${ String( rgba.length ).padStart( 9 ) } B  sha256 ${ entry.sha256.slice( 0, 12 ) }...  mean[${ s.channelMean.map( ( v ) => v.toFixed( 2 ) ).join( ',' ) }]` +
				( mipCheck ? `  mips:${ mipCheck.levels} boxErr<=${ mipCheck.boxFilterMaxAbsDiff }` : '' ) );

		}

	}

	if ( errors.length ) { console.error( `[bake] ${ errors.length } WebGPU error(s) during readback; no files written` ); process.exit( 1 ); }
	for ( const r of results ) writeFileSync( join( o.out, r.entry.file ), r.rgba );

	// ---- manifest: merge with the previous one when --only is used, so partial bakes are safe
	let manifest;
	if ( o.only && existsSync( o.manifest ) ) {

		try { manifest = JSON.parse( readFileSync( o.manifest, 'utf8' ) ); } catch { manifest = null; }

	}
	if ( ! manifest || ! Array.isArray( manifest.files ) ) manifest = { format: 'tidewater-village-maps/1', files: [] };
	const byName = new Map( manifest.files.map( ( f ) => [ f.name, f ] ) );
	for ( const r of results ) byName.set( r.entry.name, r.entry );
	manifest = {
		format: 'tidewater-village-maps/1',
		description: 'Reference Tidewater village PBR texture sets (TextureBaker.js) baked to raw RGBA8 via Node Dawn WebGPU.',
		generatedBy: 'tools/assets/bake_village_maps.mjs',
		generatedAt: new Date().toISOString(),
		reference: {
			baker: 'reference/src/world/village/TextureBaker.js (VillageTextures, SETS:574-584)',
			consumers: 'reference/src/world/village/VillageMaterials.js',
			headless: 'reference/test/headless.mjs -> npm webgpu ^0.6.1 (Dawn)',
		},
		gpu: gpuInfo,
		layout: {
			format: 'RGBA8 unorm, 4 bytes/texel, tightly packed, row-major, mip 0 only',
			texel: 'texel (px,py) = tile X=(px+0.5)/w, Y=(py+0.5)/h; raw row index = py; raw row 0 is tile Y~0',
			upload: 'GL: upload rows as-is (row 0 -> v=0) and sample uv=(X,Y); do NOT flip vertically',
			colorSpace: 'linear values in unorm8 (no sRGB encoding); use GL_RGBA8, not GL_SRGB8_ALPHA8',
			mipChain: 'reference bakes a box-filtered full chain (mip levels 1.. = exact 2x2 box of previous). Raw files carry mip 0 only; call glGenerateMipmap at load to reproduce it (verified per map: see mipChain.boxFilterMaxAbsDiff).',
			sampler: 'repeat wrap, linear mag/min, linear mipmap, 8x anisotropy (reference smpAnisoRepeat)',
			rowOrderNote: 'readTexture returns texture y=0 first = reference tile Y~0; GL v=0 is the first uploaded row, so uv.y maps directly to tile Y',
		},
		maps: MAPS.map( ( m ) => ( { name: m.name, width: m.w, height: m.h, kind: m.kind, channels: m.channels, tileMetres: m.tile } ) ),
		files: [...byName.values()].sort( ( a, b ) => MAPS.findIndex( ( m ) => m.name === a.name ) - MAPS.findIndex( ( m ) => m.name === b.name ) ),
	};
	mkdirSync( dirname( o.manifest ), { recursive: true } );
	writeFileSync( o.manifest, JSON.stringify( manifest, null, '\t' ) + '\n' );
	writeFileSync( join( o.out, 'village_maps.manifest.json' ), JSON.stringify( manifest, null, '\t' ) + '\n' );
	if ( ! o.quiet ) console.log( `[bake] manifest -> ${ rel( o.manifest ) } (+ copy in ${ rel( o.out ) })` );

	// ---- previews (tmp only; never part of the runtime assets)
	if ( o.previews && results.length ) writePreviews( o, results );

	const totalBytes = results.reduce( ( s, r ) => s + r.entry.bytes, 0 );
	if ( ! o.quiet ) console.log( `[bake] done: ${ results.length } map(s), ${ ( totalBytes / 1048576 ).toFixed( 2 ) } MiB raw in ${ rel( o.out ) }, ${ ( ( performance.now() - t0 ) / 1000 ).toFixed( 1 ) } s` );
	vt.dispose();

}

// ---- previews: per-map full-size PNG + two contact sheets ---------------------------------------
function downSample( rgba, w, h, dw, dh, kind ) {

	// box downscale to dw x dh; returns RGBA8
	const out = new Uint8Array( dw * dh * 4 );
	const sx = w / dw, sy = h / dh;
	for ( let y = 0; y < dh; y ++ ) for ( let x = 0; x < dw; x ++ ) {

		let r = 0, g = 0, b = 0, a = 0, n = 0;
		const x0 = Math.floor( x * sx ), x1 = Math.max( x0 + 1, Math.floor( ( x + 1 ) * sx ) );
		const y0 = Math.floor( y * sy ), y1 = Math.max( y0 + 1, Math.floor( ( y + 1 ) * sy ) );
		for ( let yy = y0; yy < y1; yy ++ ) for ( let xx = x0; xx < x1; xx ++ ) {

			const i = ( yy * w + xx ) * 4;
			r += rgba[ i ]; g += rgba[ i + 1 ]; b += rgba[ i + 2 ]; a += rgba[ i + 3 ]; n ++;

		}
		const o = ( y * dw + x ) * 4;
		out[ o ] = Math.round( r / n ); out[ o + 1 ] = Math.round( g / n ); out[ o + 2 ] = Math.round( b / n ); out[ o + 3 ] = Math.round( a / n );

	}
	return out;

}

function previewRGBA( rgba, w, h, kind ) {

	// "nra" and "rope"/"net" pack a normal in RG or BA: rebuild the tangent normal for the preview
	// so the maps read as blue-ish normal previews instead of red/green noise. Raw bytes are
	// untouched; previews are for humans only.
	if ( kind === 'nra' ) {

		const out = new Uint8Array( rgba.length );
		for ( let i = 0; i < rgba.length; i += 4 ) {

			const nx = rgba[ i ] / 127.5 - 1, ny = rgba[ i + 1 ] / 127.5 - 1;
			const nz = Math.sqrt( Math.max( 0, 1 - nx * nx - ny * ny ) );
			out[ i ] = Math.round( ( nx * 0.5 + 0.5 ) * 255 );
			out[ i + 1 ] = Math.round( ( ny * 0.5 + 0.5 ) * 255 );
			out[ i + 2 ] = Math.round( ( nz * 0.5 + 0.5 ) * 255 );
			out[ i + 3 ] = 255;

		}
		return out;

	}
	if ( kind === 'rope' || kind === 'net' ) {

		const out = new Uint8Array( rgba.length );
		for ( let i = 0; i < rgba.length; i += 4 ) {

			const nx = rgba[ i + 2 ] / 127.5 - 1, ny = rgba[ i + 3 ] / 127.5 - 1;
			const nz = Math.sqrt( Math.max( 0, 1 - nx * nx - ny * ny ) );
			out[ i ] = Math.round( ( nx * 0.5 + 0.5 ) * 255 );
			out[ i + 1 ] = Math.round( ( ny * 0.5 + 0.5 ) * 255 );
			out[ i + 2 ] = Math.round( ( nz * 0.5 + 0.5 ) * 255 );
			out[ i + 3 ] = 255;

		}
		return out;

	}
	// albedo/mask: straight RGBA, but show alpha as a separate checker? keep it simple: RGB + opaque
	const out = new Uint8Array( rgba.length );
	for ( let i = 0; i < rgba.length; i += 4 ) {

		out[ i ] = rgba[ i ]; out[ i + 1 ] = rgba[ i + 1 ]; out[ i + 2 ] = rgba[ i + 2 ]; out[ i + 3 ] = 255;

	}
	return out;

}

function writePreviews( o, results ) {

	mkdirSync( o.preview, { recursive: true } );
	for ( const r of results ) {

		const { entry, rgba, m } = r;
		const pv = previewRGBA( rgba, m.w, m.h, m.kind );
		writePNG( join( o.preview, `${ m.name }.png` ), m.w, m.h, pv );

	}
	// contact sheets: albedo/mask maps (woodA roofA thatchA stoneA hardA grime rope net) and
	// normal maps (woodN paintN roofN thatchN stoneN hardN); tile order = MAPS order, 4 columns.
	const sheets = [
		{ file: 'sheet_albedo_masks.png', names: [ 'woodA', 'roofA', 'thatchA', 'stoneA', 'hardA', 'grime', 'rope', 'net' ] },
		{ file: 'sheet_normals.png', names: [ 'woodN', 'paintN', 'roofN', 'thatchN', 'stoneN', 'hardN', 'rope', 'net' ] },
	];
	const TILE = 256, COLS = 4;
	for ( const sheet of sheets ) {

		const rows = Math.ceil( sheet.names.length / COLS );
		const W = COLS * TILE, H = rows * TILE;
		const img = new Uint8Array( W * H * 4 );
		// dark checker background so mask/alpha maps read
		for ( let y = 0; y < H; y ++ ) for ( let x = 0; x < W; x ++ ) {

			const c = ( ( x >> 4 ) + ( y >> 4 ) ) & 1 ? 26 : 16;
			const i = ( y * W + x ) * 4;
			img[ i ] = c; img[ i + 1 ] = c; img[ i + 2 ] = c; img[ i + 3 ] = 255;

		}
		sheet.names.forEach( ( name, k ) => {

			const r = results.find( ( q ) => q.m.name === name );
			if ( ! r ) return;
			const { rgba, m } = r;
			const pv = previewRGBA( rgba, m.w, m.h, m.kind );
			const small = downSample( pv, m.w, m.h, TILE, TILE, m.kind );
			const ox = ( k % COLS ) * TILE, oy = Math.floor( k / COLS ) * TILE;
			for ( let y = 0; y < TILE; y ++ ) for ( let x = 0; x < TILE; x ++ ) {

				const si = ( y * TILE + x ) * 4, di = ( ( oy + y ) * W + ox + x ) * 4;
				img[ di ] = small[ si ]; img[ di + 1 ] = small[ si + 1 ]; img[ di + 2 ] = small[ si + 2 ]; img[ di + 3 ] = 255;

			}

		} );
		writePNG( join( o.preview, sheet.file ), W, H, img );

	}
	if ( ! o.quiet ) console.log( `[bake] previews -> ${ rel( o.preview ) }/ (per-map native PNGs + sheet_albedo_masks.png, sheet_normals.png)` );

}

// ---- main --------------------------------------------------------------------------------------
const o = parseArgs( process.argv.slice( 2 ) );
if ( o.help ) {

	console.log( `usage: node tools/assets/bake_village_maps.mjs [options]
  --check             verify raw files against the manifest (size + sha256), no WebGPU needed
  --out <dir>         raw output dir (default osgverse/applications/tidewater_demo/assets/village)
  --manifest <path>   manifest path (default tools/assets/village_maps.manifest.json)
  --only a,b          bake only these maps (manifest entries for the others are kept)
  --preview <dir>     preview dir (default tmp/m1/village/previews)
  --no-preview        skip PNG previews
  --no-mip-check      skip the mip-chain box-filter verification
  --quiet             less logging
  --help
Maps: ${ MAPS.map( ( m ) => `${ m.name } ${ m.w }x${ m.h }` ).join( ', ' ) }` );
	process.exit( 0 );

}
if ( o.only ) {

	const bad = o.only.filter( ( n ) => ! BY_NAME.has( n ) );
	if ( bad.length ) { console.error( `unknown map(s): ${ bad.join( ', ' ) }` ); process.exit( 2 ); }

}
if ( o.check ) runCheck( o );
else await runBake( o );

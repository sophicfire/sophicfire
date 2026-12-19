// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card ENV: the ground of an environment: a site made from a few numbers in place of Tidewater's island. It is
// Tidewater's TerrainData (third_party/tidewater, MIT) with its own generate(): the same 2048 m heightfield at 1 m and
// the same masks (sand, rock, seagrass ...), so the terrain material, the shore field, the waves that break on the
// beach and the sun's shadow over the hills all work on it unchanged.
//
// Metres, y up, sea level at y = 0. The building stands at the origin on a flat pad; the sea is to the south (+z),
// where Tidewater's swell comes from.
//
//   type       'coast': land, a beach, then the sea to the south; 'island': the sea all round; 'inland': land all
//              round, hills on every side (no sea)
//   ground     the pad's height above the sea (m)
//   shore      from the building's centre to the waterline (m); an island's radius
//   beach      the beach's width (m), from the land's edge down to the water
//   pad        the flat pad's radius around the building (m)
//   hills      how high the land rises behind the site (m), 0 flat
//   seed       the noise's seed
//   place      { x, z, turn }: where the building stands on the site (m; turn in degrees), its pad with it
//   shoreline  [[x, z], ...]: points the waterline goes through (coast and island), dragged in the Site tools
//   shape      [[x, z, r, dh], ...] raise (dh > 0) or lower the ground by dh m in a circle of radius r;
//              [[x, z, r, null, h], ...] flatten it to height h; in order, after the site and the pad
//   cover      [[kind, x, z, r], ...]: the ground's surface painted, kind 'sand', 'earth' (bare soil) or 'rock'
//              (no grass or trees grow on it); 'no-sand', 'no-earth', 'no-rock' take it away (no-rock: the
//              rock a steep slope shows as well)
//   plants     [[kind, x, z, r], ...] (read from vegetation.plants): kind 'grass', 'flowers', 'trees', 'palms',
//              'no-grass', 'no-flowers', 'no-trees', 'no-palms' (that kind taken away) or 'clear' (no plants there)
//   padCover   the pad's ground: 'grass' (the default), 'sand', 'earth', or 'site' (as the ground round it, wild)
//   modelSea   (read by env.js) the model's own sea level, put on the real sea; then the pad stops at the beach so
//              the water can come up to a model's own shore

import { TerrainData } from '/app/tidewater/src/world/TerrainData.js';
import { smoothstep, clamp } from '/app/tidewater/src/util/Noise.js';

export const SITE_DEFAULTS = { type: 'coast', ground: 2.5, shore: 70, beach: 40, pad: 40, hills: 40, seed: 7 };
export const SITE_TYPES = [ 'coast', 'island', 'inland' ];

let pending = null; // TerrainData's constructor runs generate() before a subclass can keep its own fields

export class SiteTerrain extends TerrainData {

	constructor( site = {} ) {

		const s = Object.assign( {}, SITE_DEFAULTS, site );
		if ( ! SITE_TYPES.includes( s.type ) ) s.type = 'coast';
		if ( s.type === 'island' ) s.shore = Math.max( s.shore, s.pad + s.beach + 160 ); // room for a forest behind the beach
		SiteTerrain.edits( s, s );
		pending = s;
		super( s.seed );
		pending = null;
		this.site = s;
		this.generated = true;
		this.paths = [];
		// grass everywhere on the land (Tidewater's own island has it on its northern half), the meadow from just
		// below the pad's height (the pad is meadow, the wet sand not)
		this.grassZ = [ - 1100, 1100 ];
		this.meadowHeight = [ Math.min( 1.8, s.ground - 0.4 ), Math.max( 1.9, s.ground - 0.1 ) ];
		// where the waves break (Tidewater's Breakers look for the beach in this window, on the south side, where the
		// swell comes from): the shore in front of the building
		this.setBreakerSearch();

	}

	// the hand edits (place, shoreline, shape) read into the site s from the block's terrain t
	static edits( s, t ) {

		const pl = t.place || {};
		s.place = t.place;
		s.cx = Number( pl.x ) || 0;
		s.cz = Number( pl.z ) || 0;
		s.shoreline = Array.isArray( t.shoreline ) ? t.shoreline.filter( ( p ) => Array.isArray( p ) && p.length >= 2 ) : [];
		s.shape = Array.isArray( t.shape ) ? t.shape : [];
		s.cover = Array.isArray( t.cover ) ? t.cover : [];
		s.padCover = [ 'grass', 'sand', 'earth', 'site' ].includes( t.padCover ) ? t.padCover : 'grass';
		s._keys = null;
		s._offTable = null;

	}

	// Card ENV, the Site tools: the site made again in place with these edits (the pad where the building now is, the
	// waterline, the ground strokes); the GPU's copies are refreshed by EnvApp.siteChanged
	// region { i0, j0, i1, j1 } (texels): only that box made again (null: all)
	regenerate( t, region = null ) {

		const s = this.site;
		SiteTerrain.edits( s, t );
		if ( t.pad != null ) s.pad = Number( t.pad );
		const t0 = performance.now();
		const { res } = this;
		const r = region || { i0: 0, j0: 0, i1: res - 1, j1: res - 1 };
		for ( let j = r.j0; j <= r.j1; j ++ ) {

			const a = j * res + r.i0, b = j * res + r.i1 + 1;
			this.sand.fill( 0, a, b ); this.seagrass.fill( 0, a, b ); this.rock.fill( 0, a, b ); this.path.fill( 0, a, b );
			if ( this.noRock ) this.noRock.fill( 0, a, b );

		}
		this.region = r;
		pending = s;
		this.generate();
		pending = null;
		this.region = null;
		this.buildMinMax();
		this.setBreakerSearch();
		return performance.now() - t0;

	}

	setBreakerSearch() {

		const s = this.site;
		if ( s.type === 'inland' ) { this.breakerSearch = null; return; }
		const w = s.type === 'island' ? s.shore * 0.45 : 220;
		this.breakerSearch = { x0: s.cx - w, x1: s.cx + w, zSea: s.shore + 60, zLand: s.shore - s.beach - 30 };

	}

	// the box of texels (with a margin) round a box in metres
	texels( x0, z0, x1, z1, margin = 4 ) {

		const { res, texel, origin } = this;
		const c = ( v ) => Math.max( 0, Math.min( res - 1, v ) );
		return { i0: c( Math.floor( ( x0 - origin ) / texel ) - margin ), j0: c( Math.floor( ( z0 - origin ) / texel ) - margin ),
			i1: c( Math.ceil( ( x1 - origin ) / texel ) + margin ), j1: c( Math.ceil( ( z1 - origin ) / texel ) + margin ) };

	}

	// one ground stroke (a circle) applied to the heights now, while the brush moves; the texels it changed
	// (clip: only inside this box of texels)
	applyStroke( d, clip = null ) {

		const { res, texel, origin } = this, H = this.heights;
		const [ dx, dz, dr ] = d.map( Number );
		if ( ! ( dr > 0 ) || ! Number.isFinite( dx ) || ! Number.isFinite( dz ) ) return null;
		const flat = d.length >= 5 && d[ 3 ] === null, to = Number( d[ 4 ] ), dh = Number( d[ 3 ] ) || 0;
		const c = clip || { i0: 0, j0: 0, i1: res - 1, j1: res - 1 };
		const i0 = Math.max( c.i0, Math.floor( ( dx - dr - origin ) / texel ) ), i1 = Math.min( c.i1, Math.ceil( ( dx + dr - origin ) / texel ) );
		const j0 = Math.max( c.j0, Math.floor( ( dz - dr - origin ) / texel ) ), j1 = Math.min( c.j1, Math.ceil( ( dz + dr - origin ) / texel ) );
		if ( i1 < i0 || j1 < j0 ) return null;
		for ( let j = j0; j <= j1; j ++ ) for ( let i = i0; i <= i1; i ++ ) {

			const x = origin + ( i + 0.5 ) * texel, z = origin + ( j + 0.5 ) * texel;
			// a smooth dome: full in the middle, half at 64 % of the radius, none at the circle drawn
			const q = Math.hypot( x - dx, z - dz ) / dr;
			if ( q >= 1 ) continue;
			const w = ( 1 - q * q ) * ( 1 - q * q );
			const k = j * res + i;
			H[ k ] = flat && Number.isFinite( to ) ? H[ k ] + ( to - H[ k ] ) * w : H[ k ] + dh * w;

		}
		this.stroked = true;   // the height bounds are behind until the stroke is finished
		return { i0, j0, i1, j1 };

	}

	buildMinMax() {

		super.buildMinMax();
		this.stroked = false;

	}

	get hasSea() {

		return ( this.site || pending ).type !== 'inland';

	}

	// the waterline without the dragged points: a coast's z at x, an island's radius at angle a
	baseCoastZ( x ) {

		const s = this.site || pending;
		// the waterline wanders, less in front of the building (straight where the pad is)
		return s.shore + smoothstep( s.pad * 0.5, s.pad + 150, Math.abs( x - s.cx ) ) * ( 18 * Math.sin( x / 260 ) + 10 * this.noise.fbm( x / 180, 3.7, 2 ) );

	}

	baseIslandR( a ) {

		const s = this.site || pending;
		return s.shore * ( 1 + 0.18 * this.noise.fbm( Math.cos( a ) * 1.6 + 4.2, Math.sin( a ) * 1.6 - 2.7, 3 ) ) + 12 * Math.sin( 3 * a + 0.7 );

	}

	// the dragged points as offsets from the base line, by x (coast) or by angle (island), sorted
	shoreKeys() {

		const s = this.site || pending;
		if ( s._keys ) return s._keys;
		const keys = s.shoreline.map( ( [ x, z ] ) => s.type === 'island'
			? { t: Math.atan2( z, x ), d: Math.hypot( x, z ) - this.baseIslandR( Math.atan2( z, x ) ) }
			: { t: x, d: z - this.baseCoastZ( x ) } ).sort( ( a, b ) => a.t - b.t );
		return ( s._keys = keys );

	}

	// the offset the dragged points give at t: straight between them; a coast's eases back to none 150 m past its
	// end points, an island's goes round
	shoreOffset( t ) {

		// looked up in a table (every 0.5 m of x on a coast, every 1/4096 turn round an island), made once per edit
		const s = this.site || pending;
		if ( ! s.shoreline.length ) return 0;
		if ( ! s._offTable ) {

			const n = 4096, tab = new Float32Array( n + 1 );
			const island = s.type === 'island';
			for ( let i = 0; i <= n; i ++ ) tab[ i ] = this.shoreOffsetExact( island ? - Math.PI + ( i / n ) * Math.PI * 2 : - 1024 + i * 0.5 );
			s._offTable = { tab, n, island };

		}
		const { tab, n, island } = s._offTable;
		const f = island ? ( ( t + Math.PI ) / ( Math.PI * 2 ) ) * n : ( t + 1024 ) / 0.5;
		const i = Math.max( 0, Math.min( n - 1, Math.floor( f ) ) ), u = Math.max( 0, Math.min( 1, f - i ) );
		return tab[ i ] + ( tab[ i + 1 ] - tab[ i ] ) * u;

	}

	shoreOffsetExact( t ) {

		const k = this.shoreKeys();
		if ( ! k.length ) return 0;
		const s = this.site || pending;
		if ( s.type === 'island' ) {

			if ( k.length === 1 ) return k[ 0 ].d * smoothstep( 1.2, 0, Math.abs( Math.atan2( Math.sin( t - k[ 0 ].t ), Math.cos( t - k[ 0 ].t ) ) ) );
			for ( let i = 0; i < k.length; i ++ ) {

				const a = k[ i ], b = k[ ( i + 1 ) % k.length ];
				const span = ( ( b.t - a.t ) + Math.PI * 4 ) % ( Math.PI * 2 ) || Math.PI * 2;
				const u = ( ( t - a.t ) + Math.PI * 4 ) % ( Math.PI * 2 );
				if ( u <= span ) return a.d + ( b.d - a.d ) * ( u / span );

			}
			return 0;

		}
		// past the end points it eases back to the base line over as far as the points span (at least 60 m)
		const first = k[ 0 ], last = k[ k.length - 1 ];
		const ease = Math.max( 60, ( last.t - first.t ) * 0.5, Math.abs( first.d ) * 2.5, Math.abs( last.d ) * 2.5 );
		const pts = [ { t: first.t - ease, d: 0 }, ...k, { t: last.t + ease, d: 0 } ];
		if ( t <= pts[ 0 ].t || t >= pts[ pts.length - 1 ].t ) return 0;
		// a smooth curve through every point (Catmull-Rom, its slopes from the neighbours)
		const slope = ( i ) => {

			const a = pts[ Math.max( 0, i - 1 ) ], b = pts[ Math.min( pts.length - 1, i + 1 ) ];
			return ( b.d - a.d ) / Math.max( 1e-6, b.t - a.t );

		};
		for ( let i = 1; i < pts.length; i ++ ) if ( t <= pts[ i ].t ) {

			const a = pts[ i - 1 ], b = pts[ i ], h = Math.max( 1e-6, b.t - a.t ), u = ( t - a.t ) / h;
			const m0 = ( i - 1 === 0 ? 0 : slope( i - 1 ) ) * h, m1 = ( i === pts.length - 1 ? 0 : slope( i ) ) * h;
			const u2 = u * u, u3 = u2 * u;
			return ( 2 * u3 - 3 * u2 + 1 ) * a.d + ( u3 - 2 * u2 + u ) * m0 + ( - 2 * u3 + 3 * u2 ) * b.d + ( u3 - u2 ) * m1;

		}
		return 0;

	}

	// how far (x, z) is into the water (m): > 0 in the sea, < 0 on land
	shoreDist( x, z ) {

		const s = this.site || pending;
		if ( s.type === 'coast' ) return z - ( this.baseCoastZ( x ) + this.shoreOffset( x ) );
		if ( s.type === 'island' ) {

			const a = Math.atan2( z, x );
			return Math.hypot( x, z ) - ( this.baseIslandR( a ) + this.shoreOffset( a ) );

		}
		return - 1e4;

	}

	// the waterline's points (for the Site tools to draw it): a coast's across x0..x1, an island's all round
	waterline( x0 = - 600, x1 = 600, step = 10 ) {

		const s = this.site;
		const out = [];
		if ( s.type === 'coast' ) for ( let x = x0; x <= x1; x += step ) out.push( [ x, this.baseCoastZ( x ) + this.shoreOffset( x ) ] );
		else if ( s.type === 'island' ) for ( let i = 0; i <= 180; i ++ ) {

			const a = - Math.PI + i * Math.PI / 90, R = this.baseIslandR( a ) + this.shoreOffset( a );
			out.push( [ Math.cos( a ) * R, Math.sin( a ) * R ] );

		}
		return out;

	}

	// the land's height at (x, z): the pad's height, gentle swells, and hills away from the building
	landHeight( x, z ) {

		const s = this.site || pending;
		const n = this.noise;
		const r = Math.hypot( x, z );
		const away = smoothstep( s.pad + 20, s.pad + 160, Math.hypot( x - s.cx, z - s.cz ) );
		let h = s.ground + away * ( 0.8 * n.fbm( x / 90, z / 90, 3 ) + 0.6 );
		const relief = 0.55 + 0.45 * n.fbm( x / 380 + 3.1, z / 380, 4 );
		if ( s.type === 'coast' ) h += s.hills * smoothstep( 180, 900, - z ) * relief;
		else if ( s.type === 'island' ) h += s.hills * smoothstep( s.pad + 60, s.pad + 260, r ) * smoothstep( 0, s.shore * 0.5, - this.shoreDist( x, z ) ) * relief;
		else h += s.hills * ( smoothstep( 260, 950, r ) + 2.5 * smoothstep( 650, 1000, r ) ) * relief; // a ring of higher hills hides the map's edge
		return h;

	}

	// the site's height at (x, z), before the pad
	siteHeight( x, z ) {

		const s = this.site || pending;
		const n = this.noise;
		const land = this.landHeight( x, z );
		if ( s.type === 'inland' ) return land;
		const d = this.shoreDist( x, z );
		// the beach: from the land's edge down to the waterline, then the seabed shelving off
		const b = s.beach;
		if ( d < - b ) return land;
		if ( d < 0 ) {

			const t = ( d + b ) / b; // 0 at the land's edge, 1 at the waterline
			const beachH = s.ground * 0.45 * ( 1 - t ) + 0.15;
			return land * smoothstep( 0.25, 0, t ) + beachH * ( 1 - smoothstep( 0.25, 0, t ) );

		}
		const depth = Math.min( 38, d * 0.035 + d * d * 0.00004 ) + 0.8 * n.fbm( x / 60, z / 60, 2 ) * smoothstep( 20, 120, d );
		return 0.15 - depth;

	}

	generate() {

		const s = pending;
		const { res, texel, origin } = this;
		const H = this.heights, sand = this.sand, rock = this.rock, grass = this.seagrass;
		const t0 = performance.now();
		const sea = s.type !== 'inland';
		const R = this.region || { i0: 0, j0: 0, i1: res - 1, j1: res - 1 };
		for ( let j = R.j0; j <= R.j1; j ++ ) {

			const z = origin + ( j + 0.5 ) * texel;
			for ( let i = R.i0; i <= R.i1; i ++ ) {

				const x = origin + ( i + 0.5 ) * texel;
				const k = j * res + i;
				let h = this.siteHeight( x, z );
				// the building's pad: flat at the ground's height, eased into the land around it
				let t = 1 - smoothstep( s.pad, s.pad + 25, Math.hypot( x - s.cx, z - s.cz ) );
				// the pad stops at the beach: it never reaches into the water (a shore close to the building)
				if ( sea ) t *= 1 - smoothstep( - Math.min( s.beach, 12 ), - 1, this.shoreDist( x, z ) );
				h = h * ( 1 - t ) + s.ground * t;
				H[ k ] = h;
				// the pad's own ground
				if ( t > 0 && s.padCover === 'earth' ) this.path[ k ] = Math.round( 230 * t );
				if ( sea ) {

					const d = this.shoreDist( x, z );
					// sand on the beach and the seabed, thinning into the land behind it
					sand[ k ] = Math.round( 255 * clamp( Math.max( smoothstep( - s.beach - 25, - s.beach + 5, d ) * ( 1 - t ), s.padCover === 'sand' ? t : 0 ), 0, 1 ) );
					// seagrass in the shallows (1.5 to 12 m), in patches
					const depth = - h;
					if ( depth > 1.5 && depth < 12 ) grass[ k ] = Math.round( 220 * clamp( this.noise2.fbm( x / 40, z / 40, 3 ) * 2.2, 0, 1 ) * smoothstep( 1.5, 3, depth ) * smoothstep( 12, 9, depth ) );

				}

			}

		}
		// the ground shaped by hand (raised, lowered, flattened), each stroke in turn
		for ( const d of s.shape ) this.applyStroke( d, R );
		// bare rock where the hills are steep (above about 30 degrees), patchy
		for ( let j = Math.max( 1, R.j0 ); j <= Math.min( res - 2, R.j1 ); j ++ ) for ( let i = Math.max( 1, R.i0 ); i <= Math.min( res - 2, R.i1 ); i ++ ) {

			const k = j * res + i;
			const gx = ( H[ k + 1 ] - H[ k - 1 ] ) / ( 2 * texel ), gz = ( H[ k + res ] - H[ k - res ] ) / ( 2 * texel );
			const slope = Math.hypot( gx, gz );
			rock[ k ] = H[ k ] > 0.5 ? clamp( smoothstep( 0.45, 0.9, slope + 0.25 * this.noise3.fbm( i / 25, j / 25, 2 ) ), 0, 1 ) : 0;

		}
		// the ground's surface painted by hand: sand, bare earth (the worn-path mask), rock
		for ( const d of s.cover ) {

			const [ kind ] = d, [ , dx, dz, dr ] = d.map( Number );
			if ( ! ( dr > 0 ) ) continue;
			if ( kind === 'no-rock' && ! this.noRock ) this.noRock = new Float32Array( res * res );
			const i0 = Math.max( R.i0, Math.floor( ( dx - dr - origin ) / texel ) ), i1 = Math.min( R.i1, Math.ceil( ( dx + dr - origin ) / texel ) );
			const j0 = Math.max( R.j0, Math.floor( ( dz - dr - origin ) / texel ) ), j1 = Math.min( R.j1, Math.ceil( ( dz + dr - origin ) / texel ) );
			for ( let j = j0; j <= j1; j ++ ) for ( let i = i0; i <= i1; i ++ ) {

				const q = Math.hypot( origin + ( i + 0.5 ) * texel - dx, origin + ( j + 0.5 ) * texel - dz ) / dr;
				if ( q >= 1 ) continue;
				const w = 1 - smoothstep( 0.6, 1, q ), k = j * res + i;
				if ( kind === 'sand' ) sand[ k ] = Math.max( sand[ k ], Math.round( 255 * w ) );
				else if ( kind === 'earth' ) this.path[ k ] = Math.max( this.path[ k ], Math.round( 230 * w ) );
				else if ( kind === 'rock' ) { rock[ k ] = Math.max( rock[ k ], w ); if ( this.noRock ) this.noRock[ k ] *= 1 - w; }
				// taken away (the slope's own rock too)
				else if ( kind === 'no-sand' ) sand[ k ] = Math.round( sand[ k ] * ( 1 - w ) );
				else if ( kind === 'no-earth' ) this.path[ k ] = Math.round( this.path[ k ] * ( 1 - w ) );
				else if ( kind === 'no-rock' ) { rock[ k ] *= 1 - w; this.noRock[ k ] = Math.max( this.noRock[ k ], w ); }

			}

		}
		this.timings = { site: Math.round( performance.now() - t0 ) };

	}

	// Card ENV: where the plants grow (read by the scatter through EnvApp's wrap of its VegSite). Forest (0..1) in
	// patches, more of it with `vegDensity` (0..1), clear of the building's pad and of the beach.
	forestAt( x, z ) {

		const s = this.site;
		const density = this.vegDensity ?? 0.6;
		const r = Math.hypot( x - s.cx, z - s.cz );
		const d = this.shoreDist( x, z );
		const paint = this.paintAt( x, z );
		const patches = 0.5 + 0.5 * this.noise2.fbm( x / 140 + 11.3, z / 140 - 4.1, 3 );
		const lo = 1 - density;
		const wild = clamp( smoothstep( lo - 0.1, lo + 0.2, patches ), 0, 1 )
			* smoothstep( s.pad + 5, s.pad + 30, r )
			* ( this.hasSea ? smoothstep( - s.beach - 5, - s.beach - 25, d ) : 1 );
		// a pad 'as the site' takes the wild forest's edge off it
		return Math.max( wild * ( 1 - paint.no.trees ), paint.trees ) * ( 1 - paint.clear );

	}

	// the plants painted by hand at (x, z): how much of each (0..1), the latest stroke over the earlier ones
	paintAt( x, z ) {

		const out = { grass: 0, flowers: 0, trees: 0, palms: 0, clear: 0, no: { grass: 0, flowers: 0, trees: 0, palms: 0 } };
		const list = this.plants;
		if ( ! list || ! list.length ) return out;
		if ( this._paintFor !== list ) { this._paintGrid = null; this._paintFor = list; }
		if ( ! this._paintGrid ) {

			// strokes by 32 m cell, so a point looks at the few near it
			const g = new Map();
			list.forEach( ( p, n ) => {

				const [ , px, pz, pr ] = p;
				for ( let a = Math.floor( ( px - pr ) / 32 ); a <= Math.floor( ( px + pr ) / 32 ); a ++ )
					for ( let b = Math.floor( ( pz - pr ) / 32 ); b <= Math.floor( ( pz + pr ) / 32 ); b ++ ) {

						const key = a * 100003 + b;
						if ( ! g.has( key ) ) g.set( key, [] );
						g.get( key ).push( n );

					}

			} );
			this._paintGrid = g;

		}
		const cell = this._paintGrid.get( Math.floor( x / 32 ) * 100003 + Math.floor( z / 32 ) );
		if ( ! cell ) return out;
		for ( const n of cell ) {

			const [ kind, px, pz, pr ] = list[ n ];
			const w = 1 - smoothstep( pr * 0.6, pr, Math.hypot( x - px, z - pz ) );
			if ( w <= 0 ) continue;
			if ( typeof kind === 'string' && kind.startsWith( 'no-' ) ) {

				const k = kind.slice( 3 );
				if ( k in out.no ) { out.no[ k ] = Math.max( out.no[ k ], w ); out[ k ] *= 1 - w; }

			} else if ( kind === 'clear' ) {

				out.clear = Math.max( out.clear, w );
				for ( const k of [ 'grass', 'flowers', 'trees', 'palms' ] ) out[ k ] *= 1 - w;

			} else if ( kind in out ) {

				out[ kind ] = Math.max( out[ kind ], w );
				out.clear *= 1 - w;
				out.no[ kind ] *= 1 - w;

			}

		}
		return out;

	}

	// the beach's back, where dune plants and palms grow
	inBeach( x, z ) {

		const paint = this.paintAt( x, z );
		if ( paint.palms > 0.5 ) return true;
		if ( ! this.hasSea || paint.clear > 0.5 || paint.no.palms > 0.5 ) return false;
		const d = this.shoreDist( x, z );
		return d > - this.site.beach - 25 && d < 0;

	}

	coastDistance( x, z ) {

		return { d: this.shoreDist( x, z ), beachZone: 1 };

	}

	heightFn( x, z ) {

		return { h: this.generated ? this.heightAt( x, z ) : this.siteHeight( x, z ), rock: 0 };

	}

	pathDistance() {

		return Infinity;

	}

}

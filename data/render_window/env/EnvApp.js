// Copyright (c) 2026 DRG Software Solutions LLC (Tidewater's src/App.js, MIT; third_party/tidewater/LICENSE)
// Copyright (c) 2026 Wendong Wang (the changes)
// SPDX-License-Identifier: MIT AND MPL-2.0
//
// Card ENV: the environment the render window shows a building in, made of Tidewater's systems (third_party/tidewater,
// its own WebGPU engine): the sky and its clouds, the sun through the day, the sea with the waves breaking on the
// beach, the ground of a site (SiteTerrain), and the picture's post chain. Adapted from Tidewater's App.js: the island,
// its village, boat, reef, animals and the fishing game are left out; the site, the building and the camera come from
// Sophicfire.

import { Vector3, MathUtils, Mesh, Group } from '/app/tidewater/src/engine/index.js';
import { GPU } from '/app/tidewater/src/engine/gpu/GPU.js';
import { SunShadows } from '/app/tidewater/src/engine/render/Shadows.js';
import { FrameUniforms } from '/app/tidewater/src/engine/render/Frame.js';
import { Engine } from '/app/tidewater/src/core/Engine.js';
import { Input } from '/app/tidewater/src/core/Input.js';
import { CDLOD } from '/app/tidewater/src/core/CDLOD.js';
import { G } from '/app/tidewater/src/core/Globals.js';
import { SceneRenderer, LAYERS } from '/app/tidewater/src/core/SceneRenderer.js';
import { Atmosphere, SUN_ILLUMINANCE } from '/app/tidewater/src/sky/Atmosphere.js';
import { Sky, sunDirectionFromTime } from '/app/tidewater/src/sky/Sky.js';
import { SkyProClouds } from '/app/tidewater/src/sky/SkyProClouds.js';
import { Environment } from '/app/tidewater/src/sky/Environment.js';
import { TerrainGPU } from '/app/tidewater/src/world/TerrainGPU.js';
import { Terrain } from '/app/tidewater/src/world/Terrain.js';
import { computeShoreField, shoreFieldSteps } from '/app/tidewater/src/world/ShoreField.js';
import { WORLD } from '/app/tidewater/src/world/WorldLayout.js';
import { OceanFFT } from '/app/tidewater/src/ocean/OceanFFT.js';
import { WaterSurface } from '/app/tidewater/src/ocean/WaterSurface.js';
import { WaterMaterial } from '/app/tidewater/src/ocean/WaterMaterial.js';
import { createFoamTexture } from '/app/tidewater/src/ocean/FoamTexture.js';
import { ShoreWaves } from '/app/tidewater/src/ocean/ShoreWaves.js';
import { ShoreSim } from '/app/tidewater/src/ocean/ShoreSim.js';
import { Caustics } from '/app/tidewater/src/ocean/Caustics.js';
import { installUnderwaterLighting } from '/app/tidewater/src/ocean/UnderwaterLighting.js';
import { RefractionPass } from '/app/tidewater/src/ocean/RefractionPass.js';
import { installGroundBounce } from '/app/tidewater/src/materials/GroundBounce.js';
import { LocalLights } from '/app/tidewater/src/materials/LocalLights.js';
import { WaterQuery } from '/app/tidewater/src/ocean/WaterQuery.js';
import { Breakers } from '/app/tidewater/src/ocean/Breakers.js';
import { SurfFoam } from '/app/tidewater/src/ocean/SurfFoam.js';
import { Spray } from '/app/tidewater/src/fx/Spray.js';
import { SeaDetail } from '/app/tidewater/src/ocean/SeaDetail.js';
import { Underwater, LENS_REACH } from '/app/tidewater/src/post/Underwater.js';
import { PostFX } from '/app/tidewater/src/post/PostFX.js';
import { AirHaze } from '/app/tidewater/src/post/AirHaze.js';
import { updateCameraVelocity, useStaticVelocity } from '/app/tidewater/src/post/CameraVelocity.js';
import { Vegetation } from '/app/tidewater/src/world/Vegetation.js';
import { VegSite } from '/app/tidewater/src/world/vegetation/Scatter.js';
import { vegParams } from '/app/tidewater/src/world/vegetation/VegNodes.js';

// Tidewater's plant scatter reads its island: forest above 9 m and on slopes, dune plants in its bay. On a site that
// can say where its forest and beach are (SiteTerrain.forestAt, inBeach), the scatter asks the site instead.
if ( ! VegSite.prototype.sfWrapped ) {

	const cover = VegSite.prototype.cover, inBay = VegSite.prototype.inBay, obstacleDist = VegSite.prototype.obstacleDist;
	// the model's objects where they stand now (one building moved away from the others), besides the footprint
	VegSite.prototype.obstacleDist = function ( x, z ) {

		const d = obstacleDist.call( this, x, z );
		return this.terrain.builtDist ? Math.min( d, this.terrain.builtDist( x, z ) ) : d;

	};
	VegSite.prototype.cover = function ( x, z, out = {} ) {

		cover.call( this, x, z, out );
		if ( this.terrain.forestAt ) out.forest = clamp01( Math.max( this.terrain.forestAt( x, z ), out.forest * 0.35 ) );
		return out;

	};
	VegSite.prototype.inBay = function ( x, z ) {

		return this.terrain.inBeach ? this.terrain.inBeach( x, z ) : inBay.call( this, x, z );

	};
	VegSite.prototype.sfWrapped = true;

}
function clamp01( v ) {

	return v < 0 ? 0 : v > 1 ? 1 : v;

}
import { SiteTerrain } from './SiteTerrain.js';
import { Weather } from './Weather.js';

const _up = new Vector3( 0, 1, 0 );

const NIGHT_EXPOSURE = 8; // times the day's

export class EnvApp {

	// `env`: the environment's parts (see env.js ENV_DEFAULTS)
	constructor( env ) {

		this.env = env;
		const d = env.daylight || {};
		this.settings = {
			timeOfDay: d.time ?? 16.2,
			sunAzimuth: d.azimuth ?? 0,
			timeSpeed: d.speed ?? 0,
			exposure: env.exposure ?? 0.55,
			renderScale: env.renderScale ?? 1,
			// autoScale: true lets the scale drawn at go down by itself when frames are missed (renderScale the best
			// it goes to). Off by default, as it makes the picture softer; 0.6 saves about 8.5 ms a frame of 24-28
			// (a 772-object model, 1920 x 1080)
			autoScale: env.autoScale === true,
		};
		this.fps = 0;
		// the compass direction the sea lies in from the building (degrees, 180 = south: the site's own layout); the
		// building, the camera and the sun's path turn by the same angle, so the sun keeps to the building's compass
		const facing = Number( env.terrain?.seaFacing ?? 180 );
		this.turn = MathUtils.degToRad( ( ( facing - 180 ) % 360 + 540 ) % 360 - 180 );
		this.seaOn = env.terrain?.type !== 'inland' && env.ocean?.on !== false;

	}

	async init( onProgress = () => {} ) {

		const env = this.env;
		const progress = async ( p, text ) => {

			onProgress( p, text );
			await new Promise( ( r ) => requestAnimationFrame( () => setTimeout( r, 0 ) ) );

		};
		await progress( 0.02, 'Starting WebGPU…' );
		const engine = this.engine = new Engine( document.getElementById( 'app' ) );
		await engine.init();
		const renderer = engine;
		this.weather = new Weather( document.getElementById( 'app' ) );
		const { scene, camera } = engine;
		camera.near = 0.1;
		camera.updateProjectionMatrix();
		this.renderer = renderer;
		this.scene = scene;
		this.camera = camera;
		this.input = new Input( engine.domElement );

		// ---------------------------------------------------------------- sky
		await progress( 0.05, 'Building the atmosphere…' );
		this.atmosphere = new Atmosphere( renderer );
		this.sky = new Sky( this.atmosphere );
		if ( env.atmosphere?.clouds !== false ) {

			this.clouds = new SkyProClouds( renderer, this.atmosphere );
			if ( this.clouds.ready ) await this.clouds.ready;
			this.sky.clouds = this.clouds;

		}
		this.csm = this.shadows = new SunShadows( { size: 2048, splits: [ 10, 60, 400 ], lightMargin: 200, normalBias: [ 0.015, 0.06, 0.3 ], bias: 0.00002 } );
		this.shadows.layerMask = ( 1 << LAYERS.OPAQUE ) | ( 1 << LAYERS.TRANSPARENT );
		this.environment = new Environment( renderer, scene, this.sky );

		// ---------------------------------------------------------------- site
		await progress( 0.1, 'Shaping the site…' );
		// the island's reef zone (its terrain shading) is moved off the map
		WORLD.reef.center.set( 1e6, 0, 1e6 );
		WORLD.reef.radius = 1;
		this.terrainData = new SiteTerrain( env.terrain || {} );
		this.terrainData.plants = Array.isArray( env.vegetation?.plants ) ? env.vegetation.plants : [];
		const place = this.terrainData.site;
		// Plants (Tidewater's: palms, a rainforest canopy, shrubs, bananas, ferns, grass), kept clear of the building:
		// its footprint stands in for Tidewater's village; "near the village" and the start point are the building.
		if ( env.vegetation?.on !== false ) {

			await progress( 0.14, 'Planting…' );
			WORLD.village.center.set( place.cx, 0, place.cz );
			WORLD.spawn.position.set( place.cx, 0, place.cz );
			this.terrainData.vegDensity = env.vegetation?.density ?? 0.6;
			this.terrainData.vegClimate = env.vegetation?.climate === 'temperate' ? 'temperate' : 'tropical';
			this.canopyLook( env );
			this.plant( env.vegetation?.footprints || [] );

		}
		this.shoreField = computeShoreField( this.terrainData, { res: 512, swellDir: [ WORLD.swellDir.x, WORLD.swellDir.y ] } );
		this.terrainGPU = new TerrainGPU( this.terrainData, this.shoreField );
		this.terrain = new Terrain( { scene, terrainData: this.terrainData, terrainGPU: this.terrainGPU, renderer } );
		this.terrain.mesh.material.appliesHillShadow = true;

		// the building (filled by env.js from Sophicfire's model)
		this.modelTurn = new Group();
		this.setPlace( env.terrain?.place );
		this.model = new Group();
		this.model.name = 'sophicfire-model';
		this.modelTurn.add( this.model );
		scene.add( this.modelTurn );

		// ---------------------------------------------------------------- ocean
		await progress( 0.2, 'Simulating the sea…' );
		this.fft = new OceanFFT( renderer );
		this.foamTexture = createFoamTexture( renderer );
		this.oceanLOD = new CDLOD( { gridSize: 32, leafSize: 8, levels: 12, minY: - 25, maxY: 25 } );
		// no sea under ground the water never reaches (the swash's highest, as the lighting takes it, and a little)
		this.oceanLOD.skip = ( x, z, size ) => ! this.seaAll && ! this.terrainData.stroked && this.terrainData.boundsFor( x, z, x + size, z + size )[ 0 ] + 1 > this.waterReach() + 0.3;
		this.surface = new WaterSurface( { fft: this.fft, cdlod: this.oceanLOD, foamTexture: this.foamTexture } );
		this.surface.terrain = this.terrainGPU;
		this.seaDetail = new SeaDetail();
		this.surface.detail = this.seaDetail;
		this.shore = new ShoreWaves( this.terrainGPU );
		this.surface.shore = this.shore;
		this.caustics = new Caustics( renderer, this.fft );
		this.caustics.detail = this.seaDetail;
		this.shoreSim = new ShoreSim( renderer, { terrainGPU: this.terrainGPU, shore: this.shore } );
		this.surface.shoreSim = this.shoreSim;
		this.terrain.wetness = {
			modules: [ this.shoreSim.module ],
			code: /* wgsl */`
fn terrainWetness( xz: vec2f, h: f32 ) -> vec2f {
	let s = shoreSimSample( xz );
	let inside = shoreSimInside( shoreSimUvOf( xz ) );
	let band = 1.0 - smoothstep( 0.0, 0.45, h );
	return vec2f( max( s.y, band * ( 1.0 - inside ) ), shoreSimSandFoam( xz, s, h ) );
}`,
		};
		this.terrain.finalizeMaterial();
		this.surfFoam = new SurfFoam( { shoreSim: this.shoreSim } );
		this.surface.foamShading = ( args ) => this.surfFoam.shading( args );

		this.underwaterLighting = installUnderwaterLighting( {
			fft: this.fft, caustics: this.caustics, clouds: this.clouds, terrain: this.terrainGPU,
			shore: this.shore, surface: this.surface, shoreSim: this.shoreSim,
		} );
		installGroundBounce( { terrain: this.terrainGPU, clouds: this.clouds } );
		this.sceneRenderer = new SceneRenderer( engine.meshRenderer, scene, camera );
		this.refraction = new RefractionPass( { meshRenderer: engine.meshRenderer, scene, camera, sceneRenderer: this.sceneRenderer, scale: 0.5 } );
		this.sceneRenderer.onBeforeWater = () => this.refraction.render( G.seaLevel.value );
		if ( this.sky.background ) this.sceneRenderer.background = this.sky.background;
		this.localLights = new LocalLights();
		this.terrain.mesh.traverse( ( o ) => {

			if ( o.material ) for ( const m of Array.isArray( o.material ) ? o.material : [ o.material ] ) m.localLightsCheap = true;

		} );
		this.waterMaterial = new WaterMaterial( {
			surface: this.surface, sky: this.sky, sceneCopy: this.sceneRenderer.opaqueCopy, sceneDepthHalf: this.sceneRenderer.opaqueDepthHalf.texture, refraction: this.refraction,
			hullMask: this.sceneRenderer.hullMaskRT.texture, hullMaskActive: this.sceneRenderer.hullMaskActive,
		} );
		this.waterMaterial.clouds = this.clouds;
		this.ocean = new Mesh( this.oceanLOD.geometry, this.waterMaterial );
		this.ocean.frustumCulled = false;
		this.ocean.receiveShadow = true;
		this.ocean.layers.set( LAYERS.WATER );
		useStaticVelocity( this.terrain.mesh );
		scene.add( this.ocean );
		this.ocean.visible = this.seaOn;
		this.query = new WaterQuery( renderer, this.surface );
		this.spray = new Spray( renderer, { query: this.query, terrain: this.terrainGPU, sceneCopy: this.sceneRenderer.opaqueCopy, clouds: this.clouds } );
		scene.add( this.spray.mesh );
		this.makeBreakers();

		// ---------------------------------------------------------------- post
		await progress( 0.3, 'Preparing the picture…' );
		this.underwater = new Underwater( {
			depthTexture: this.sceneRenderer.sceneRT.depthTexture, maskTexture: this.sceneRenderer.waterMaskTexture,
			query: this.query, caustics: this.caustics, fft: this.fft,
		} );
		this.waterMaterial.cameraWaterHeightNode = this.query.cameraState().x;
		this.haze = new AirHaze( {
			depthTexture: this.sceneRenderer.sceneRT.depthTexture, underwater: this.underwater, atmosphere: this.atmosphere,
			sky: this.sky, clouds: this.clouds, terrain: this.terrainGPU, csm: this.csm,
		} );
		this.post = new PostFX( renderer, { sceneRenderer: this.sceneRenderer, camera, underwater: this.underwater, clouds: this.clouds, sunDir: this.atmosphere.sunDir, haze: this.haze } );
		G.exposure.value = this.settings.exposure;
		this.setWeather( env.weather || {} );
		this.setRenderScale( this.settings.renderScale );
		this.updateSun();

		// a first view until Sophicfire sends its camera: from the beach, up at the site
		this.setView( { eye: [ 40, 6, 120 ], target: [ 0, 6, 0 ], fov: 50 } );

		await progress( 0.36, 'Compiling shaders…' );
		await this.precompile();
		await progress( 0.96, 'Warming up…' );
		for ( let i = 0; i < 2; i ++ ) {

			this.frame( 1 / 60 );
			await GPU.queue.onSubmittedWorkDone();

		}

	}

	async precompile() {

		const mr = this.engine.meshRenderer;
		const refr = this.refraction.enabled;
		if ( ! this.post._built ) {

			this.post._build();
			this.post._outW = 0;

		}
		await GPU.pipelinesReady();
		mr.precompiling = true;
		this.refraction.enabled = true;
		try {

			this.frame( 1 / 60 );

		} catch ( e ) {

			console.warn( 'precompile failed', e );

		}
		mr.precompiling = false;
		this.refraction.enabled = refr;
		await GPU.pipelinesReady();
		await GPU.queue.onSubmittedWorkDone();

	}

	// ---------------------------------------------------------------- camera

	// { eye, target, fov } in metres, y up (the page's frame, as Sophicfire sends it)
	setView( c ) {

		const cam = this.camera;
		cam.position.set( c.eye[ 0 ], c.eye[ 1 ], c.eye[ 2 ] );
		cam.up.copy( _up );
		cam.lookAt( new Vector3( c.target[ 0 ], c.target[ 1 ], c.target[ 2 ] ) );
		if ( c.fov ) cam.fov = c.fov;
		cam.updateProjectionMatrix();
		cam.updateMatrixWorld( true );

	}

	// ---------------------------------------------------------------- sun / sky

	updateSun() {

		const s = this.settings;
		// a presentation's stop may give the sun's direction itself (sunOverride, in the site's frame)
		const dir = this.sunOverride ? this.sunOverride.clone().normalize()
			: sunDirectionFromTime( s.timeOfDay ).applyAxisAngle( _up, MathUtils.degToRad( s.sunAzimuth || 0 ) + this.turn );
		this.atmosphere.sunDir.value.copy( dir );
		const night = MathUtils.smoothstep( - dir.y, 0.02, 0.18 );
		G.night.value = night;
		this.sky.starIntensity.value = night;
		const moon = new Vector3( - dir.x, Math.abs( dir.y ) * 0.8 + 0.25, - dir.z ).normalize();
		this.sky.moonDir.value.copy( moon );
		G.sunDir.value.copy( dir.y > - 0.07 ? dir : moon );

	}

	applyAtmosphereReadback() {

		const a = this.atmosphere;
		if ( ! a.sunTransmittance ) return;
		const sunTrue = a.sunDir.value;
		const sunUp = sunTrue.y > - 0.07;
		const T = a.sunTransmittance;
		const horizonFade = MathUtils.smoothstep( sunTrue.y, - 0.03, 0.02 );
		if ( sunUp ) G.sunColor.value.setRGB( T[ 0 ], T[ 1 ], T[ 2 ] ).multiplyScalar( SUN_ILLUMINANCE * horizonFade * ( this.sunDim ?? 1 ) );
		else G.sunColor.value.setRGB( 0.6, 0.7, 1.0 ).multiplyScalar( 0.12 * G.night.value );
		const irr = a.skyIrradiance;
		const nightAmb = 0.012 * G.night.value;
		G.skyIrradiance.value.setRGB( irr[ 0 ] + nightAmb * 0.6, irr[ 1 ] + nightAmb * 0.7, irr[ 2 ] + nightAmb );
		G.horizonColor.value.setRGB( a.horizon[ 0 ], a.horizon[ 1 ], a.horizon[ 2 ] );

	}

	// ---------------------------------------------------------------- loop

	start() {

		this.engine.start( ( dt ) => this.frame( dt ) );

	}

	frame( dt ) {

		const t0 = performance.now();
		if ( this.beforeFrame ) this.beforeFrame( dt );
		this._frame( dt );
		const ms = performance.now() - t0;
		this.cpuMs = this.cpuMs === undefined ? ms : this.cpuMs * 0.95 + ms * 0.05;
		this._autoScaleStep( dt );
		const f = this._fps || ( this._fps = { acc: 0, n: 0 } );
		f.acc += dt;
		f.n ++;
		if ( f.acc >= 0.5 ) {

			this.fps = f.n / f.acc;
			f.acc = 0;
			f.n = 0;

		}

	}

	_frame( dt ) {

		GPU.beginFrame();
		FrameUniforms.fields.frameIndex.value = GPU.frame;
		const s = this.settings;
		G.dt.value = dt;
		G.time.value += dt;
		if ( s.timeSpeed !== 0 ) s.timeOfDay = ( s.timeOfDay + dt * s.timeSpeed + 24 ) % 24;
		if ( this.onFrame ) this.onFrame( dt );
		this.updateSun();
		this.atmosphere.update( dt, this.camera.position.y );
		this.applyAtmosphereReadback();

		const sea = this._seaInView();
		if ( sea.any ) this.fft.update( dt );
		this.seaDetail.update( dt );
		this.query.setCamera( this.camera.position.x, this.camera.position.z );
		this.query.update();
		if ( this.query.cpuValid ) {

			const h0 = this.query.cpu[ 0 ];
			const h = Number.isFinite( h0 ) ? h0 : ( this.cameraWaterHeight ?? 0 );
			G.cameraUnderwater.value = this.camera.position.y < h - LENS_REACH ? 1 : 0;
			G.cameraWaterHeight.value = h;
			this.cameraWaterHeight = h;

		}
		if ( this.seaOn ) {

			if ( sea.caustics ) this.caustics.update();
			if ( sea.shore ) this.shoreSim.update();

		}
		this.underwaterLighting.update( this.camera, { use: [ sea.near, sea.far ], everyOther: ! this.seaAll && ! ( this._auto && this._auto.hold ) } );
		this.breakers.mesh.material.visible = this.spray.mesh.material.visible = sea.any;
		if ( ! this.engine.meshRenderer.precompiling ) this.refraction.enabled = sea.ground;
		if ( this.seaOn && sea.any ) {

			this.breakers.update( this.camera );
			this.spray.update();

		}
		if ( this.clouds ) this.clouds.update( dt, this.camera );
		this.environment.update( dt );

		this.terrain.update( this.camera );
		if ( this.vegetation ) this.vegetation.update( dt, this.camera );
		this.localLights.update( this.camera, dt );

		// at night the eye gets used to the dark: by the moon alone the land and the buildings would be black
		G.exposure.value = s.exposure * Math.pow( NIGHT_EXPOSURE, MathUtils.smoothstep( - this.atmosphere.sunDir.value.y, - 0.01, 0.1 ) );
		updateCameraVelocity( this.camera );
		this.post.lens.update( dt, this.camera.position.y < ( this.cameraWaterHeight ?? 0 ) );
		if ( this.post.flare ) {

			this.post.flare.setDepthHeight( this.sceneRenderer.sceneRT.height );
			this.post.flare.update( this.camera, dt, { aboveWater: this.camera.position.y > ( this.cameraWaterHeight ?? 0 ) - 0.02 } );

		}
		this.post.beginFrame();
		this.underwater.updateCamera( this.camera );
		this.shadows.render( this.scene, this.engine.meshRenderer, this.shadows.update( this.camera, G.sunDir.value ) );
		this.sceneRenderer.render();
		if ( this.post.flare ) this.post.flare.kernel.dispatch( 1 );
		this.post.render();
		this.post.endFrame();
		GPU.submit();
		this.input.endFrame();
		this.weather.update( dt, this.camera, this.engine.canvas.width, this.engine.canvas.height );

	}

	// the highest the water gets on the shore (m)
	waterReach() {

		return this.shore.amplitude.value * 1.5 + 1.2;

	}

	// What of the sea this view needs. The sea's squares are chosen first (none under dry land): with none in view the
	// waves, the light under water and the rest stop, and go on where they were; with some, only what reaches them.
	// seaAll (measuring): everything each frame, as before.
	// environment.ocean.inFull (for comparing pictures) does the same.
	_seaInView() {

		const full = this.env.ocean?.inFull === true;
		if ( full !== !! this._inFull ) {

			this._inFull = this.seaAll = full;
			this.underwaterLighting.skipDry = this.waterMaterial.writesOver = ! full;

		}
		// environment.vegetation.inFull (for comparing pictures): the plants drawn as before, everything lit and worked out
		if ( this.vegetation && this.env.vegetation?.inFull === true && ! this._plantsFull ) {

			this._plantsFull = true;
			for ( const m of [ ...this.vegetation.materials, this.vegetation.grass.material ] ) m.stopsDropped = m.depthFirst = m.skipsAbsent = m.shadowOneTap = false;

		}
		this.oceanLOD.update( this.camera );
		this._seaFrames = ( this._seaFrames || 0 ) + 1;
		if ( this.seaAll || this.engine.meshRenderer.precompiling ) return { any: true, ground: true, near: true, far: true, caustics: true, shore: true };
		const out = { any: false, ground: false, near: false, far: false, caustics: false, shore: false };
		if ( ! this.seaOn ) return out;
		const lod = this.oceanLOD, a = lod.nodeArray, c = this.camera.position;
		const t = this.terrainData, t0 = t.origin, t1 = t.origin + t.size;
		const s0 = this.shoreSim.uMin.value, s1 = this.shoreSim.uSize.value;
		for ( let i = 0; i < lod.count; i ++ ) {

			const x = a[ i * 4 ], z = a[ i * 4 + 1 ], s = a[ i * 4 + 2 ];
			out.any = true;
			if ( x > t1 || z > t1 || x + s < t0 || z + s < t0 ) continue;   // beyond the site: deep sea, no ground
			out.ground = true;
			const d = Math.hypot( Math.max( x - c.x, 0, c.x - x - s ), Math.max( z - c.z, 0, c.z - z - s ) );
			if ( d < 95 ) out.near = true;
			if ( d < 730 ) out.far = true;
			if ( d < 500 ) out.caustics = true;
			if ( x < s0.x + s1 && z < s0.y + s1 && x + s > s0.x && z + s > s0.y ) out.shore = true;

		}
		if ( this._seaFrames < 600 ) out.shore = out.any = true;   // the first 10 s: the foam and the wet sand come up
		return out;

	}

	// the GPU's work so far done (a picture's warm-up frames are not queued without end)
	async idle() {

		await GPU.queue.onSubmittedWorkDone();

	}

	// Weather: clouds (0 clear .. 1 overcast), fog (0 .. 1), wind (m/s, blowing toward windDir in degrees from north,
	// clockwise), rain and snow (0 .. 1). Rain and snow bring their clouds and some fog with them.
	setWeather( w ) {

		const wet = Math.max( w.rain || 0, w.snow || 0 );
		const clouds = Math.max( w.clouds ?? 0.49, wet ? 0.75 + 0.25 * wet : 0 );
		if ( this.clouds ) this.clouds.coverage.value = clouds;
		const fog = Math.max( w.fog || 0, wet * 0.4 );
		this.haze.density.value = 1.6 + 120 * fog * fog;
		// overcast: the sun's direct light fades (soft or no shadows); the grey of the sky is drawn over the picture
		const overcast = MathUtils.smoothstep( clouds, 0.65, 0.95 );
		this.sunDim = 1 - 0.85 * overcast;
		this.weather.overcast = Math.max( overcast, wet ) * 0.6;
		const wind = w.wind ?? 7;
		G.windSpeed.value = wind;
		const a = MathUtils.degToRad( w.windDir ?? 200 ) + this.turn;
		// the compass in the page's frame: north is -z, east +x
		const dir = [ Math.sin( a ), - Math.cos( a ) ];
		if ( G.windDir ) G.windDir.value.set( dir[ 0 ], dir[ 1 ] );
		this.weather.set( { rain: w.rain || 0, snow: w.snow || 0, wind, windDir: dir } );
		// an overcast or a wet day is darker: less light from the sun, a little more exposure to make up some of it
		this.settings.exposure = ( this.env.exposure ?? 0.55 ) * ( 1 + 0.6 * Math.max( 0, clouds - 0.5 ) );
		this.weatherNow = { clouds, fog, wind, windDir: w.windDir ?? 200, rain: w.rain || 0, snow: w.snow || 0 };

	}

	// What changes without building again: the time of day, the weather, the sea and the plants shown or not.
	// the plants scattered over the site (again after a change: the old ones taken away)
	// box { x0, z0, x1, z1 } (m): only the plants there placed again (null: all)
	plant( footprints, box = null ) {

		const t0 = performance.now();
		this.terrainData.builtDist = footprints.builtDist || null;
		WORLD.village.center.set( this.terrainData.site.cx, 0, this.terrainData.site.cz );
		WORLD.spawn.position.set( this.terrainData.site.cx, 0, this.terrainData.site.cz );
		const away = { p: { x: 1e5, z: 1e5 } }; // no boardwalk (without one Tidewater clears its island's own)
		const village = { getFootprints: () => footprints, path: { samples: [ away, away ], width: 0 }, center: WORLD.village.center };
		// placed again in the same plants (a new set each time would leave the GPU more to compile and keep)
		if ( this.vegetation ) {

			this.vegetation.rescatter( village, this.renderer && this.renderer.meshRenderer, box );
			useStaticVelocity( this.vegetation.group );
			return performance.now() - t0;

		}
		this.vegetation = new Vegetation( { scene: this.scene, terrain: this.terrainData, village } );
		useStaticVelocity( this.vegetation.group );
		this.vegetation.group.traverse( ( o ) => {

			if ( o.material ) for ( const m of Array.isArray( o.material ) ? o.material : [ o.material ] ) {

				m.underwaterLighting = 'none';
				m.localLightsCheap = true;

			}

		} );
		return performance.now() - t0;

	}

	// the waves breaking on the beach, found along the waterline (again after it moved)
	makeBreakers() {

		if ( this.breakers ) {

			// the old waves let go (their buffers and material)
			const b = this.breakers;
			this.scene.remove( b.mesh );
			// only what the waves own (the ocean, shore, sky and spray they read are shared)
			for ( const k of [ 'uniforms', 'stations', 'crest', 'kernel' ] ) {

				const v = b[ k ];
				if ( v && typeof v.destroy === 'function' ) try { v.destroy(); } catch ( e ) { /* gone */ }

			}
			try { b.mesh.material.dispose(); b.mesh.geometry.dispose(); } catch ( e ) { /* gone */ }

		}
		this.breakers = new Breakers( this.renderer, {
			surface: this.surface, shore: this.shore, terrainData: this.terrainData, sky: this.sky,
			spray: this.spray, clouds: this.clouds,
		} );
		this.scene.add( this.breakers.mesh );
		this.breakers.mesh.visible = this.spray.mesh.visible = this.seaOn;

	}

	// Card ENV, the Site tools: the site changed in place (where the building stands, the waterline, the ground):
	// made again on the CPU, its GPU copies, the shore field and the breaking waves refreshed, the plants scattered
	// again; plantsOnly: only the plants changed. The times taken (ms) are given back.
	// shore: the shore field again (the water's edge may have moved); breakers: the breaking waves found again (only
	// when the waterline was dragged: they are compiled anew)
	// plantBox { x0, z0, x1, z1 } (m): where the plants may have changed (null: everywhere)
	siteChanged( terrain, plants, footprints, { region = null, ground = true, shore = false, breakers = false, plants: replant = true, plantBox = null } = {} ) {

		const ms = {};
		this.terrainData.plants = Array.isArray( plants ) ? plants : [];
		if ( ground ) {

			ms.site = Math.round( this.terrainData.regenerate( terrain, region ) );
			ms.gpu = Math.round( this.terrainGPU.refresh( region ) );
			ms.gpuParts = this.terrainGPU.refreshMs;

		}
		this.lastSiteMs = ms;
		// the shore field (the whole sea: it can't be made for a part) and the plants a moment later, once for edits
		// close together: the ground shows at once and a stroke is never held up
		if ( shore && this.terrainData.hasSea ) { this._shorePending = true; if ( breakers ) this._breakersPending = true; }
		if ( replant && this.vegetation ) {

			// the boxes of all of them (one without a box: everywhere)
			const p = this._plantBox;
			this._plantBox = p === undefined ? plantBox : ( p && plantBox ? { x0: Math.min( p.x0, plantBox.x0 ), z0: Math.min( p.z0, plantBox.z0 ), x1: Math.max( p.x1, plantBox.x1 ), z1: Math.max( p.z1, plantBox.z1 ) } : null );
			this._plantPending = true;

		}
		if ( this._shorePending || this._plantPending ) {

			clearTimeout( this._replant );
			this._editRun = ( this._editRun || 0 ) + 1;   // an unfinished _afterEdits gives way to the next one
			if ( this._plantPending && this.onPlanting ) this.onPlanting();
			this._replant = setTimeout( () => this._afterEdits( footprints, ms ), 150 );

		}
		return ms;

	}

	async _afterEdits( footprints, ms ) {

		const run = this._editRun;
		if ( this._shorePending ) {

			// a little at a time, so that no frame waits for it
			const t0 = performance.now();
			const steps = shoreFieldSteps( this.terrainData, { res: 512, swellDir: [ WORLD.swellDir.x, WORLD.swellDir.y ] } );
			let field = null, busy = 0;
			while ( ! field ) {

				const t = performance.now();
				do { const r = steps.next(); if ( r.done ) field = r.value; } while ( ! field && performance.now() - t < 5 );
				busy += performance.now() - t;
				if ( ! field ) await new Promise( ( r ) => setTimeout( r, 8 ) );
				if ( this._editRun !== run ) return;

			}
			ms.shoreBusy = Math.round( busy );
			this.shoreField = field;
			this.terrainGPU.setShoreField( this.shoreField );
			if ( this._breakersPending ) this.makeBreakers();
			ms.shore = Math.round( performance.now() - t0 );
			this._shorePending = this._breakersPending = false;

		}
		if ( this._plantPending && this.vegetation ) {

			const box = this._plantBox;
			this._plantBox = undefined;
			this._plantPending = false;
			ms.plants = Math.round( this.plant( footprints, box ) );
			if ( this.vegetation.rescatterMs ) ms.plantParts = this.vegetation.rescatterMs;

		}
		if ( this.onPlanted ) this.onPlanted( ms );

	}

	// where the building stands on the site (the Site tools drag it): moved by x, z (m), turned by turn (degrees,
	// counter-clockwise seen from above) on top of the sea's direction
	setPlace( place ) {

		const p = place || {};
		this.placeTurn = MathUtils.degToRad( Number( p.turn ) || 0 );
		this.modelTurn.position.set( Number( p.x ) || 0, Number( p.y ) || 0, Number( p.z ) || 0 );
		this.modelTurn.rotation.y = this.turn + this.placeTurn;
		this.modelTurn.updateMatrixWorld( true );

	}

	// 2026-12-24 (docs/commands/feedback_0_4_0.md): how the trees and shrubs look. vegetation.light: how light their
	// leaves are drawn (1: as Tidewater draws them, a deep Caribbean forest that came out nearly black beside a
	// building in sun; 1.45 by default); vegetation.climate: 'tropical' (the island's own plants) or 'temperate' (no
	// palms, bananas or large tropical leaves; the trees as oak, beech, maple and birch, the shrubs plain or
	// flowering white); vegetation.season for a temperate wood: 'summer', 'autumn', 'spring'.
	canopyLook( env ) {

		const v = env.vegetation || {};
		const light = Number.isFinite( + v.light ) ? Math.min( 2.5, Math.max( 0.5, + v.light ) ) : 1.45;
		const season = { summer: 0, autumn: 1, fall: 1, spring: 2 }[ String( v.season || 'summer' ).toLowerCase() ] ?? 0;
		vegParams.fields.canopyLook.value.set( light, v.climate === 'temperate' ? 1 : 0, season, 0 );

	}

	applyLive( env ) {

		this.env = env;
		this.canopyLook( env );
		const d = env.daylight || {};
		Object.assign( this.settings, { timeOfDay: d.time ?? 16.2, sunAzimuth: d.azimuth ?? 0, timeSpeed: d.speed ?? 0 } );
		this.seaOn = env.terrain?.type !== 'inland' && env.ocean?.on !== false;
		this.ocean.visible = this.seaOn;
		this.breakers.mesh.visible = this.spray.mesh.visible = this.seaOn;
		if ( this.vegetation ) this.vegetation.group.visible = env.vegetation?.on !== false;
		this.setWeather( env.weather || {} );
		this.updateSun();

	}

	// v: the best scale (the drawing's size against the window's, upscaled by the TAA); with autoScale the scale drawn
	// at may be lower
	setRenderScale( v ) {

		const scale = MathUtils.clamp( Math.round( ( Number( v ) || 1 ) * 20 ) / 20, 0.5, 1 );
		this.settings.renderScale = scale;
		const a = this._auto || ( this._auto = { scale, dts: [], since: 0, calm: 0, failed: 0, failedAt: - 1e9, hold: false } );
		a.scale = Math.min( a.scale, scale );
		if ( ! this.settings.autoScale ) a.scale = scale;
		this._applyScale( a.hold ? scale : a.scale );

	}

	_applyScale( s ) {

		this.scaleNow = s;
		this.post.setScale( s );
		if ( this.clouds ) this.clouds.resolutionScale = s;

	}

	// pictures and videos at the best scale (hold = true) until let go
	holdBestScale( hold ) {

		const a = this._auto;
		if ( ! a ) return;
		a.hold = !! hold;
		a.dts = []; a.since = 0; a.calm = 0;
		this._applyScale( hold ? this.settings.renderScale : a.scale );

	}

	// Automatic resolution: missed frames (the window's frames more than 18 ms apart, the median over a second) take
	// the scale down toward 13 ms a frame; after 5 s without missed frames it tries 0.05 higher, never a scale that
	// missed frames in the last 20 s (the GPU's own time is no guide: Apple's GPUs overlap frames). Steps of 0.05:
	// each change sizes the render targets again. Measured on a 772-object model, the scale is a modest lever (0.6
	// saves 3 to 5 ms of 18 to 23): most of a frame's cost does not go with the area.
	_autoScaleStep( dt ) {

		const a = this._auto;
		if ( ! a || a.hold || ! this.settings.autoScale ) return;
		const now = performance.now();
		if ( dt > 0 && dt < 0.25 ) a.dts.push( dt * 1000 );
		a.since += dt;
		a.calm = ( a.calm || 0 ) + dt;
		if ( a.since < 1 || a.dts.length < 20 ) return;
		const frame = a.dts.slice().sort( ( x, y ) => x - y )[ Math.floor( a.dts.length / 2 ) ];
		a.dts = [];
		a.since = 0;
		const best = this.settings.renderScale, min = Math.min( best, 0.6 );
		let next = a.scale;
		if ( frame > 18 ) {

			next = Math.max( min, Math.floor( a.scale * Math.sqrt( 13 / frame ) * 20 ) / 20 );
			if ( next === a.scale && a.scale > min ) next = Math.round( ( a.scale - 0.05 ) * 20 ) / 20;
			a.failed = a.scale; a.failedAt = now;
			a.calm = 0;

		} else if ( a.calm >= 5 && a.scale < best ) {

			const up = Math.min( best, Math.round( ( a.scale + 0.05 ) * 20 ) / 20 );
			if ( ! ( up >= a.failed && now - a.failedAt < 20000 ) ) next = up;
			a.calm = 0;

		}
		if ( next !== a.scale ) {

			a.scale = next;
			this._applyScale( next );
			if ( this.onScale ) this.onScale( next, { frame } );

		}

	}

}

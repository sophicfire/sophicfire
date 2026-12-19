// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Rain and snow for an environment scene. Tidewater has clouds and haze but no precipitation: this draws it on a
// 2D canvas laid over the WebGPU one. The drops and flakes live in a box of air that moves with the camera (60 m
// across), fall with the wind, and are projected with the camera each frame: streaks for rain, soft dots for snow.
// A picture or a video frame is the WebGPU canvas with this layer drawn over it (composite()).

import { Vector3 } from '/app/tidewater/src/engine/index.js';

const BOX = 60; // m: the air around the camera that holds the drops
const HALF = BOX / 2;

export class Weather {

	constructor( host ) {

		this.canvas = document.createElement( 'canvas' );
		Object.assign( this.canvas.style, { position: 'absolute', inset: '0', width: '100%', height: '100%', pointerEvents: 'none' } );
		host.appendChild( this.canvas );
		this.ctx = this.canvas.getContext( '2d' );
		this.rain = 0;
		this.snow = 0;
		this.wind = 0;
		this.windDir = [ 1, 0 ];
		this.pos = new Float32Array( 0 );
		this.seed = new Float32Array( 0 );
		this.count = 0;
		this.overcast = 0; // 0..1: a grey veil over the picture (an overcast or wet day)
		this.time = 0;
		this._v = new Vector3();
		this._w = new Vector3();

	}

	// rain, snow: 0..1 (how heavy); wind: m/s; windDir: [x, z] (where the wind blows to)
	set( { rain = 0, snow = 0, wind = 0, windDir = [ 1, 0 ] } = {} ) {

		this.rain = Math.max( 0, Math.min( 1, rain ) );
		this.snow = Math.max( 0, Math.min( 1, snow ) );
		this.wind = wind;
		const l = Math.hypot( windDir[ 0 ], windDir[ 1 ] ) || 1;
		this.windDir = [ windDir[ 0 ] / l, windDir[ 1 ] / l ];
		const n = Math.round( this.rain * 14000 + this.snow * 9000 );
		if ( n !== this.count ) {

			this.count = n;
			this.pos = new Float32Array( n * 3 );
			this.seed = new Float32Array( n );
			for ( let i = 0; i < n; i ++ ) {

				this.pos[ i * 3 ] = ( Math.random() - 0.5 ) * BOX;
				this.pos[ i * 3 + 1 ] = ( Math.random() - 0.5 ) * BOX;
				this.pos[ i * 3 + 2 ] = ( Math.random() - 0.5 ) * BOX;
				this.seed[ i ] = Math.random();

			}

		}
		this.canvas.style.display = '';

	}

	get active() {

		return this.count > 0 || this.overcast > 0;

	}

	// the drops' velocity (m/s); snow drifts a little on its own
	velocity( i, out ) {

		const s = this.seed[ i ];
		if ( this.snow > this.rain ) {

			const t = this.time * ( 0.6 + s ) + s * 40;
			return out.set( this.windDir[ 0 ] * this.wind * 0.6 + 0.5 * Math.sin( t ), - ( 0.9 + 0.6 * s ), this.windDir[ 1 ] * this.wind * 0.6 + 0.5 * Math.cos( t * 1.3 ) );

		}
		return out.set( this.windDir[ 0 ] * this.wind * 0.5, - ( 8 + 2 * s ), this.windDir[ 1 ] * this.wind * 0.5 );

	}

	update( dt, camera, width, height ) {

		if ( ! this.active ) {

			this.canvas.style.display = 'none';
			return;

		}
		this.time += dt;
		const c = this.canvas;
		if ( c.width !== width || c.height !== height ) {

			c.width = width;
			c.height = height;

		}
		const ctx = this.ctx;
		ctx.clearRect( 0, 0, width, height );
		if ( this.overcast > 0 ) {

			// grey, a little lighter toward the top (the overcast sky)
			const g = ctx.createLinearGradient( 0, 0, 0, height );
			g.addColorStop( 0, `rgba(176,182,190,${ 0.55 * this.overcast })` );
			g.addColorStop( 1, `rgba(120,126,134,${ 0.3 * this.overcast })` );
			ctx.fillStyle = g;
			ctx.fillRect( 0, 0, width, height );

		}
		if ( ! this.count ) return;
		const cam = camera.position;
		const snow = this.snow > this.rain;
		const v = this._v, w = this._w;
		ctx.lineCap = 'round';
		ctx.strokeStyle = 'rgba(210,218,228,0.45)';
		ctx.fillStyle = 'rgba(250,250,255,0.85)';
		ctx.beginPath();
		const px = ( x, y ) => [ ( x * 0.5 + 0.5 ) * width, ( 0.5 - y * 0.5 ) * height ];
		for ( let i = 0; i < this.count; i ++ ) {

			const k = i * 3;
			this.velocity( i, w );
			// move, and wrap into the box around the camera
			for ( let a = 0; a < 3; a ++ ) {

				const d = a === 0 ? w.x : a === 1 ? w.y : w.z;
				const cc = a === 0 ? cam.x : a === 1 ? cam.y : cam.z;
				let p = this.pos[ k + a ] + d * dt;
				let r = p - cc;
				r = ( ( r + HALF ) % BOX + BOX ) % BOX - HALF;
				this.pos[ k + a ] = cc + r;

			}
			v.set( this.pos[ k ], this.pos[ k + 1 ], this.pos[ k + 2 ] ).applyMatrix4( camera.matrixWorldInverse );
			const depth = - v.z;
			if ( depth < 0.4 ) continue;
			v.applyMatrix4( camera.projectionMatrix );
			if ( v.x < - 1.1 || v.x > 1.1 || v.y < - 1.1 || v.y > 1.1 ) continue;
			const [ x0, y0 ] = px( v.x, v.y );
			if ( snow ) {

				const r = Math.max( 0.9, Math.min( 5, 40 / depth ) ) * ( height / 900 );
				ctx.moveTo( x0 + r, y0 );
				ctx.arc( x0, y0, r, 0, Math.PI * 2 );

			} else {

				// a streak: where the drop was a few hundredths of a second ago
				v.set( this.pos[ k ] - w.x * 0.03, this.pos[ k + 1 ] - w.y * 0.03, this.pos[ k + 2 ] - w.z * 0.03 ).applyMatrix4( camera.matrixWorldInverse );
				if ( - v.z < 0.4 ) continue;
				v.applyMatrix4( camera.projectionMatrix );
				const [ x1, y1 ] = px( v.x, v.y );
				ctx.moveTo( x0, y0 );
				ctx.lineTo( x1, y1 );

			}

		}
		if ( snow ) ctx.fill();
		else {

			ctx.lineWidth = Math.max( 1, height / 900 );
			ctx.stroke();

		}

	}

	// the picture: the WebGPU canvas with the rain or snow over it
	composite( source, type, quality, extra ) {

		const more = ( extra || [] ).some( ( c ) => c && c.width );
		if ( ! this.active && ! more ) return source.toDataURL( type, quality );
		const out = document.createElement( 'canvas' );
		out.width = source.width;
		out.height = source.height;
		const ctx = out.getContext( '2d' );
		ctx.drawImage( source, 0, 0 );
		if ( this.active ) ctx.drawImage( this.canvas, 0, 0, out.width, out.height );
		for ( const c of extra || [] ) if ( c && c.width ) ctx.drawImage( c, 0, 0, out.width, out.height );
		return out.toDataURL( type, quality );

	}

}

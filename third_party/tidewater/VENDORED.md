# Tidewater, vendored for the render window's environment (card ENV)

- Source: https://github.com/dgreenheck/tidewater, commit 4811ba48d795197de5621985f404e765c0b7c0ef (2026-12-17)
- Licence: MIT (LICENSE); credits for data in CREDITS.md
- Copied: src/, public/clouds/, public/textures/smaa/, LICENSE, CREDITS.md, README.md. Not copied: the game's models
  (public/models) and sounds (public/audio), ui/, docs/, tools/, tests.
- Changed (each marked "Sophicfire" in the code):
  1. The files' base path: `( import.meta.env && import.meta.env.BASE_URL ) || globalThis.TIDEWATER_BASE || '/'`
     (8 files); env.html sets TIDEWATER_BASE to /app/tidewater/public/.
  2. src/engine/gpu/GPU.js asks for 16 uniform buffers a stage (clamped to the adapter); Safari's default 12 is one
     short for one of its shaders.
  3. src/ocean/Breakers.js: buildStations takes zSea and zLand, and the terrain's breakerSearch, so the waves break on
     a site's own beach.
  4. src/world/vegetation/Scatter.js, buildGrassMask: the terrain may give grassZ (where grass grows; the island's
     northern half by default) and meadowHeight (from what height the meadow starts; 2.5 to 4.5 m by default).
  5. src/world/TerrainGPU.js: refreshHeights(box) and refresh(box) write an edited terrain to the GPU again in place;
     src/world/terrain/TerrainBake.js: bakeTerrainMaps(terrain, region) bakes only a box (the Site tools).
  6. src/world/Vegetation.js: rescatter(village, meshRenderer, region) scatters the plants again in the same instance,
     only inside a box, and frees the old instances' buffers; src/world/vegetation/GrassField.js: setMask(mask).
  7. src/engine/render/MeshRenderer.js: forgetAttribute(geometry, src) frees one per-instance attribute's buffer; a
     disposed material's pipelines are dropped from the cache.
  8. src/world/vegetation/Scatter.js: a seed per scatter cell (a box scattered again gives what the whole would),
     scatterVegetation(site, seed, {region, keep}), buildGrassMask(site, region, prev), and the paint's "no" kinds
     (no grass, no flowers, no trees, no palms).
  9. src/world/TerrainGPU.js, src/world/terrain/TerrainBake.js, src/world/Terrain.js, src/materials/GroundBounce.js:
     the mask byte also carries where rock was taken away (noRock), so a steep slope's own rock can be erased.
  10. The sea worked out only where it can show: src/core/CDLOD.js (skip: squares left out), src/ocean/
     UnderwaterLighting.js (update's use and everyOther, dry texels skipped), src/ocean/WaterMaterial.js and
     src/engine/render/MeshRenderer.js (writesOver: the opaque sea is written, not blended).
  11. The plants' lighting made cheaper, by material options in src/engine/render/Material.js: stopsDropped (a discarded
     fragment ends there), depthFirst (depth drawn first, then only what is seen is lit), skipsAbsent (a plant out of
     view or not drawn at its distance ends early in the vertex work), shadowOneTap (the sun's shadow from one lookup a
     frame past the first cascade; 'near' for grass, close by too). In src/engine/render/MeshShader.js, MeshRenderer.js
     and wgsl/lighting.js (sunShadowOneTap); used by src/world/Vegetation.js and src/world/vegetation/ (Impostors.js,
     VegMaterials.js, VegNodes.js, GrassField.js).
  12. src/world/ShoreField.js: shoreFieldSteps, the same calculation in small steps (a generator), so an edited site
     spreads it over several frames.
  13. src/world/vegetation/Scatter.js: trees and palms painted by hand (terrain.paintAt, terrain.plants) planted by a
     pass of their own, before and apart from the island's rules; what was cleared by hand taken out at the end.
  14. Every shader: smoothstep( high, low, x ) with constant limits the wrong way round written
     ( 1.0 - smoothstep( low, high, x ) ), the same value: older WebGPUs (Edge WebView2 131 on Windows) refuse the first
     ("smoothstep called with 'low' not less than 'high'"). No such limits in a shader again: they pass on a Mac.
  15. src/engine/gpu/GPU.js: an adapter with fewer than 21 textures a shader stage is refused at once, with its number.
  16. How the trees and shrubs look, a uniform of the plants' own (src/world/vegetation/VegNodes.js, vegParams.canopyLook:
     light, climate, season) read in src/world/vegetation/VegMaterials.js: the leaves' colour times `light`; with the
     temperate climate the four trees coloured as oak, beech, maple and birch (autumn and spring colours by season), the
     shrubs plain with white flowers or red berries, beech bark grey and birch bark white, a far birch's trunk pale.
     Tidewater's own look is canopyLook = (1, 0, 0, 0).
  17. src/world/vegetation/Scatter.js, scatterVegetation: a temperate site (terrain.vegClimate) has no palms, young palms,
     bananas, monsteras, elephant ears, heliconias or strelitzias; one palm in three is a tree instead, each banana clump a
     shrub.

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Coast" (card ENV, docs/commands/render_window.md): an environment scene, drawn by Tidewater's WebGPU
// engine (third_party/tidewater): the building on land above a long beach, the sea to the south (seaFacing turns it: 90 puts the sea to the east). The model stands on a level pad in the middle. Everything below can be changed
// here or in the window's Environment panel (it writes this block back): the site, the sea, the plants, the time of
// day, the weather.
export const name = 'Coast';
export const renderer = 'environment';

export const environment = {
    terrain: { type: 'coast', seaFacing: 180 },
    ocean: { on: true },
    // the trees: 'tropical' (palms, a rainforest canopy, bananas) or 'temperate' (oak, beech, maple, birch; then
    // season: 'summer', 'autumn' or 'spring')
    vegetation: { on: true, density: 0.6, climate: 'tropical' },
    daylight: { time: 16.5 },
    weather: { clouds: 0.49, fog: 0, rain: 0, snow: 0, wind: 7 },
};

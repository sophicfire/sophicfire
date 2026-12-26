// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Built-in scene "Inland" (card ENV, docs/commands/render_window.md): an environment scene, drawn by Tidewater's WebGPU
// engine (third_party/tidewater): land all round, a ring of hills, woods in patches; no sea. The model stands on a level pad in the middle. Everything below can be changed
// here or in the window's Environment panel (it writes this block back): the site, the sea, the plants, the time of
// day, the weather.
export const name = 'Inland';
export const renderer = 'environment';

export const environment = {
    terrain: { type: 'inland' },
    ocean: { on: true },
    // the trees: 'temperate' (oak, beech, maple, birch; season 'summer', 'autumn' or 'spring') or 'tropical' (palms, a
    // rainforest canopy, bananas)
    vegetation: { on: true, density: 0.6, climate: 'temperate', season: 'summer' },
    daylight: { time: 11 },
    weather: { clouds: 0.49, fog: 0, rain: 0, snow: 0, wind: 7 },
};

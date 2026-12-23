# Command

A space fleet strategy game in development: carriers, battleships, destroyers, frigates, fighters,
torpedoes, shields, and cloaked ships hunted by anti-stealth forces. You play the admiral; AI captains
and crews carry out (or push back on) your orders.

## What's here

- `textsim/` - the first playable version: a text-only C++17 battle simulator
  (sim core, CLI, data-driven ship classes, scenarios, counter tests, AI arena tool).
  See [its README](textsim/README.md) for build and play instructions,
  [ENGINE_API.md](textsim/ENGINE_API.md) for the engine interface, and
  [GUESSES.md](textsim/GUESSES.md) for design calls still open for review.
- `index.html` - browser prototype (real-time-with-pause star map).
- `unreal/SilentFleet/` - the Unreal version: the command table, using the same sim core.
  See [its README](unreal/SilentFleet/README.md).
- `docs/setting-the-sundering.md` - civil war setting and factions (The Sundering).
- `roster-numbers-archive-2026-12-17.md` - archived roster and numbers notes.

## Quick start

    cd textsim
    cmake -S . -B build && cmake --build build -j
    ./build/silentfleet data/scenarios/first_contact.scn

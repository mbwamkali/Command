# Command

A space fleet strategy game in development: carriers, battleships, destroyers, frigates, fighters,
torpedoes, shields, and cloaked ships hunted by anti-stealth forces. You play the admiral; AI captains
and crews carry out (or push back on) your orders.

## What's here

- `silent-fleet/textsim/` - the first playable version: a text-only C++17 battle simulator
  (sim core, CLI, data-driven ship classes, scenarios, counter tests, AI arena tool).
  See [its README](silent-fleet/textsim/README.md) for build and play instructions,
  [ENGINE_API.md](silent-fleet/textsim/ENGINE_API.md) for the engine interface, and
  [GUESSES.md](silent-fleet/textsim/GUESSES.md) for design calls still open for review.
- `silent-fleet/index.html` - browser prototype (real-time-with-pause star map).
- `silent-fleet/docs/setting-the-sundering.md` - civil war setting and factions (The Sundering).
- `silent-fleet/roster-numbers-archive-2026-12-17.md` - archived roster and numbers notes.

## Quick start

    cd silent-fleet/textsim
    cmake -S . -B build && cmake --build build -j
    ./build/silentfleet data/scenarios/first_contact.scn

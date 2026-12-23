# Silent Fleet: text battle simulator (first version)

A text-only, real-time-with-pause fleet battle simulation. There are no graphics. You give orders while
a battle clock runs, and crews and pilots report through a feed ("Contact!", "Torpedoes in the water!",
"K3 is missing from radar").

## Build and run (Linux, macOS, WSL)

    cmake -S . -B build && cmake --build build -j
    ./build/silentfleet data/scenarios/first_contact.scn
    ./build/silentfleet data/scenarios/carrier_duel.scn
    ./build/counter_tests data            # scripted battles that check the counters

Needs a C++17 compiler (tested with g++ 13 and clang) and CMake 3.16+. No other libraries.

Options: `--script file` runs orders from a file, `--seed N` replays a battle with a different
seed, `--spectate` lets the AI fight both sides, `--feed 0-3` sets how chatty the feed is.

## Playing

- `until` runs the clock until something important happens (new contact, torpedoes, a ship lost) and pauses.
- `run 10` runs 10 minutes, `step 30` runs 30 seconds.
- `live 60` keeps the clock running at 60x while you type orders. Press Enter on an empty line or type `p` to pause.
  It also pauses itself on critical reports (`autopause off` stops that).
- `status`, `contacts`, `air`, `map` show your fleet, the contact plot, your squadrons and an ASCII plot.
- Easiest way to give orders: `sel` opens a numbered menu. Pick who (a task group, a task unit, a ship,
  or as admiral a single wing), then a category, then an order, then a target. Only orders that make
  sense for that selection right now are listed. Each pick runs, and shows, the typed command it stands for.
- Typed orders: `move`, `head`, `speed`, `screen`, `hold`, `attack`, `retreat`, `evade`, `fire`, `ammo`, `torp`,
  `ping`, `cloak`, `jump`. Type `help` for the full list. Crews answer anything else in their own words
  ("What are you talking about, Admiral? We don't have the ability to order resupply.").
- `org` shows the fleet organization, built automatically like a navy's: task force (TF 1), task groups
  (TG 1.1, one per capital ship with its escorts), task units (TU 1.1.1). Each gets a simple name
  (Alpha, Beta...) and a contents line. Orders sent to a unit or group by name or number (`attack Gamma K1`,
  `move 1.1 10 5`) are joint orders: the leader shares out the work (gunfire, torpedo run, spotter, cover,
  reserve) and reports the plan. `group` and `role` let you adjust units and roles.
- Carriers take jobs, not loadouts: `cover cv1 [ship]`, `strike cv1 K1`, `scout cv1 x y`, `recall cv1`.
  The air boss picks the aircraft. An admiral can go around the carrier with `override <wing> ...`;
  the wing may not obey, and it costs the carrier's morale.
- Crews weigh orders: a ship told to sit still under fire weaves instead, and a ship told to attack
  something it can't hurt says so and refuses.
- Scenarios can set `rank captain|commodore|admiral`. A captain commands one ship, a commodore the
  flagship's task group, an admiral everything.
- Distances are in spans (1 span = 10 km). Bearings are compass degrees from your flagship.
- You only see what your sensors see. Enemies are contacts (K1, A2...) that climb a ladder:
  faint blip, then contact (size only), then identified (class).
- You are a commander aboard your flagship, not a gunner. Every ship, your own included, is crewed
  by AI: you give orders, and the crew carries them out with its own skill (aim, reload, damage
  control). A ship follows your last order for 10 minutes; after that, and for any ship you never
  ordered, its captain and crew act on their own judgement (`captains off` stops that).
  `flag <ship>` moves you to another ship.

## Playing over the sim service

The battle can also run as its own program, with clients joining over the network (Unreal will be one later):

```
./build/sf-service data/scenarios/first_contact.scn --port 7300     # owns the battle and the clock (paused at start)
./build/sf-client --port 7300                                       # in another terminal: type orders as in the console
```

`live 30`, `p`, `run 10` and `step 10` drive the service's clock, so every connected client sees the same battle.
Other programs speak the same JSON lines (see ENGINE_API.md). Check it with `python3 tools/service_test.py build`.

## Tuning without rebuilding

`data/tuning.cfg` holds every crew skill effect, the crew grades (green, trained, regular, veteran, elite),
how much skill matters overall (`skill_weight`), the point premium per grade, the default AI doctrine
level and the carrier launch speed. Edit and run again. Scenarios can give a ship a grade by name
(`ship 0 battleship bb1 0 0 90 veteran Resolute`) and set a side's AI with `ailevel <side> <1|2>`.

## Space terrain

`data/terrain.cfg` holds every terrain number (Jared 2026-12-21, decisions log item 19). Scenarios place zones:
`zone asteroid 0 0 50` (x, y in spans, radius in km, optional strength), `zone nebula|radiation|debris ...`,
`lane <station> <bearing> [width_km]` for a cleared exit out of the asteroid field a station sits in, and
`glare <bearing>` for the star. `debris = 1` in terrain.cfg makes every destroyed ship leave a debris field
(off by default until the farm A/B is in). Example: `data/scenarios/rock_harbor.scn`. In the arena,
`MIDWAY_TERRAIN=asteroid,nebula,radiation,glare` (each with optional `:numbers`), `MIDWAY_LANES=270,90` and
`MIDWAY_DEBRIS=1` set it up around the Outpost. With no zones, no glare and debris off, every battle runs exactly
as before.

## Arena (AI and skill testing)

`./build/arena data skill 40` sweeps one side's crew skill, `./build/arena data grades 40` plays every crew
grade against every other, and `./build/arena data ai 2 1 80` plays AI doctrine level 2 against level 1.
All battles are AI against AI, with sides and listing order alternated. Latest results are in arena-results/.

## Layout

    include/sf/     core headers: math, data, world (entities, events, orders, groups), ai, menu, scenario
    src/core/       the simulation: no console, no rendering. This is what an Unreal port reuses.
    src/report/     report feed wording, shared by any view
    src/cli/        the text frontend: command parser, tables, live clock
    examples/       frame_dump: a view with no console (JSON frames)
    data/classes.cfg  every ship, craft and torpedo number (placeholders, see GUESSES.md)
    data/scenarios/   scenario files (plain text, documented in include/sf/scenario.hpp)
    tests/          counter tests
    tools/arena.cpp many AI-vs-AI battles for tuning skill and doctrine

The core is a fixed-step simulation (1 simulated second per step) with a seeded RNG, so the same
seed and orders give the same battle. The frontend talks to it only through the order API
(`World::orderMove`, `orderLaunch`, ...) and reads state plus a structured event stream (`Event`).
A renderer or an Unreal port would replace `src/cli`, not the core. See ENGINE_API.md for the
interface a view uses and the list of plumbing still missing. `save <file>` in the console writes a
replay; `./build/silentfleet --replay file` plays it back.

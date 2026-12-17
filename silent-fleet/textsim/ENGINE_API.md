# Engine interface: how a 2D or 3D view plugs in

The text console is only one view. Everything a later 2D table, 3D view or Unreal port needs
goes through the same small surface. Nothing in `src/core` prints, draws or reads input.

## Layers

| Layer | Folder | Depends on | Job |
|---|---|---|---|
| Core (`sfcore`) | `include/sf`, `src/core` | nothing | rules, sensors, AI crews, orders, replay |
| Report (`sfreport`) | `src/report` | core | turns events into crew and pilot lines |
| Text console | `src/cli` | report | typed commands, tables, ASCII plot, live clock |
| Example view | `examples/frame_dump.cpp` | report | JSON frame per tick, no console |

## The loop a view runs

```cpp
ClassDB db; db.load("data/classes.cfg", err);
World w(db); ScenarioExtras ex; loadScenario("data/scenarios/x.scn", w, ex, err);
Battle b(w, ex.playerSide);
Reporter rep(w, ex.playerSide);
while (running) {
    // 1. orders from the UI, any time between ticks
    w.orderAttack(shipId, contactObjId);          // or w.apply(OrderRecord{...})
    // 2. advance one simulated second (call N times per real second for time compression)
    for (auto& e : b.tick()) if (e.side == mySide || e.side == -1) showFeed(rep.format(e), e);
    // 3. draw what this side can see
    for (auto& o : w.view(mySide)) draw(o, lerp(o.prevPos, o.pos, alpha));
    for (auto& im : w.impacts) splash(im);
    for (auto& sv : w.salvos) for (int k = 0; k < sv.points.size(); ++k) tracer(w.shellPos(sv, k, w.time() - 1 + alpha));
}
```

## Connection points that exist now

- **Orders in:** one function per order on `World` (`orderMove`, `orderLaunch`, ...), each returning
  `""` or the reason it was refused. The same orders as data: `OrderRecord` plus `World::apply`.
- **Events out:** `Battle::tick()` returns structured `Event`s (kind, priority, side that hears it,
  actor, subject, count, value, position). `Reporter::format` turns one into a feed line. A view can
  also key sounds, camera cues or subtitles off `Event::kind`.
- **Fog of war:** `World::view(side)` gives own units exactly and enemies only as contacts
  (designation, quality, position error, class once identified). Draw from this, never from `ships`.
- **Smooth motion:** ships, squadrons and torpedoes keep `prevPos`/`prevHeading` from the step before,
  so a view running at 60 fps can interpolate between 1-second steps.
- **Shells and torpedoes:** each salvo keeps its origin, fire time and fall points; `shellPos` gives a
  shell's position at any moment for tracers. `World::impacts` lists every landing in the last step.
- **Tactical overlay:** `World::sensorRanges(ship)` gives current radar, hearing, ping, gun, AA,
  point-defence and torpedo ranges, already reduced by damage.
- **Replay:** every successful order goes into `World::orderLog`. `Battle::saveReplay` writes scenario,
  seed and orders; `--replay file` plays it back exactly (tested: identical feed, identical state).
- **Organization:** `World::groups` holds the task force, task groups and task units (number, name,
  leader, duties, current joint order). `membersOf`, `contents`, `orderGroup`, `groupForm/Add/Remove/
  Leader/Disband` and `setRole` are the API. All are recorded orders, so replays include them.
- **Carrier jobs and overrides:** `orderAirTask(carrier, Cover|Strike|Scout|Recall, ...)`; the crew AI
  picks aircraft. `orderOverride(wing, ...)` reaches past the carrier (random obey roll, morale cost).
- **Order menu as data:** `menuFor(world, side, selection, rank)` returns the orders that apply right
  now, grouped by category, with the target each needs. A 2D or 3D view draws the same list.
- **Crew pushback:** `World::assess(ship, order, target)` answers aye, adapted (with what they will do
  instead) or refused (with a reason) before an order is given. Unit leaders report plans and
  break-offs as `GroupReport` events; crews answer with `CrewReply` events.
- **Data:** every class number is in `data/classes.cfg`; scenarios are text files.
- **Loading from memory:** `ClassDB::loadText`, `Tuning::loadText` and `loadScenarioText` take the file's text
  instead of a path, so Unreal can read data through its own file system (or from packed content) and hand the
  text over. The path versions still work and are unchanged.
- **Table frame (`src/report/table.hpp`):** `TableView(world, side).frame(foldKm)` returns everything a
  planning-table view draws in one go: own ships with hull numbers (`BB-1`), type codes, names, task unit,
  course to their move order, current ranges, hull and shield fractions; contacts labelled `K3` until
  identified and `K3 · BB` after, "last known" when lost; escorts within `foldKm` of their unit leader
  folded into the leader's marker (`foldedTypes`, largest first); shell tracers and visible impacts; and the
  plot log (`addEvents` after each `tick`, returns the top priority so the view can drop time compression).
  The browser sketch in `silent-fleet/table/` shows the intended look.

## Gaps to plan for (not built yet)

Most important first.

1. **Saving mid-battle state.** Replay rebuilds a battle by re-running it. A save game, or a campaign
   that carries damaged ships into the next battle, needs a full snapshot of `World` written and read back.
2. **Same results on every platform.** Replays match on one build. Windows, Linux and Unreal builds
   may round `sin`, `cos` and `log` differently and drift apart. Replays shared between machines, or
   lockstep multiplayer, would need fixed-point maths or our own maths functions.
3. **Order preview.** Crew pushback is built (`assess`). Still missing: asking "what would this order
   do" (path, time to arrive, ranges) before giving it. Orders still apply at once with no delay or
   signalling.
4. **Air wings as groups.** Squadrons in the air are not yet grouped into flights, squadrons and air
   wings with their own numbers; the carrier stands for its whole air group.
5. **Third dimension.** Everything uses `Vec2` on one plane, as agreed. 3D movement means `Vec3` in the
   core, and that is easier to do early than late.
6. **Finer steps for fast craft.** Fighters move up to 330 m per 1-second step, which is fine for the
   table view. Close dogfights in 3D would need sub-steps for aircraft.
7. **Threading.** `World` is not thread-safe. A renderer on another thread should copy `view(side)` after
   each tick (the console's live mode uses a lock).
8. **Terrain and stations.** No nebulae, dust fields, star glare or stations yet. Sensors and movement
   will need a terrain query.
9. **A narrow facade for Unreal.** Unreal can compile the core as a third-party module, but a small
   header that hides internal structs would keep the port stable while the rules change.
10. **Scenario and fleet-builder API.** Ships can be added but not removed or edited, and there is no
    budget check (points, crew, escorts) yet.
11. **Balance telemetry.** A per-battle log (hits, losses, time to kill) would speed up tuning.

# Guesses made while building (for Jared to review)

Jared asked for the build to go ahead without waiting for answers. These are the calls I made.
Each is easy to change later; most are numbers in `data/classes.cfg`.

## Scope of this first version
- **In:** battleship, carrier, heavy cruiser, AA cruiser, both Shades (hunter-killer, carrier-killer),
  destroyer, destroyer escort, frigate, three corvette configurations (AA, torpedo, sub hunter), gunboat.
  Craft: interceptor, multirole, superiority fighter, scout, bomber, heavy bomber.
- **Left for later:** titan, fleet carrier, stealth carrier, jammer scout, drones, tug, oiler,
  ammunition ship, docking, EMP, decoys and breaching, missiles, fuel, captain morale and loyalty,
  firing arcs, 3D. Scheduled reinforcements are in (exit burst reported to both sides).
- All combat is on one flat plane, as agreed.

## Rules I had to pin down
- **Clock:** 1 simulated second per step. `live` runs it at a chosen speed while you type.
- **Contact ladder:** blip (rough position, about 3 km error), contact (size class), identified (class).
  A contact goes "missing from radar" after 60 seconds unseen. An attack order on a contact that
  stays lost for 15 minutes is dropped.
- **Bearings:** every report gives bearing and range from the flagship, so reports line up.
- **You command, crews fight (Jared, Dec 17):** even on your own ship the crew is AI controlled.
  You never fire a gun yourself; you give orders and rely on the crew's skill. The flagship is just
  the ship you are aboard, used as the reference for bearings and ranges. Every ship, the flagship
  included, follows your latest order for 10 minutes and otherwise acts on its captain's judgement.
  `captains off` makes ships do only what you say. Crew skill sets gun scatter, reload speed and
  damage control speed.
- **Still a guess:** orders take effect at once. A crew delay based on skill or signals (lamp,
  radio, courier from the captains plan) would come later.
- **Guns** fire at where the target will be. Weaving (`evade`) and course changes make shells miss,
  which matters more at long range. Big shells that land near a hidden ship can still hit it.
- **Crew picks rounds** on auto: armour-piercing against cruisers and bigger, high explosive against smaller.
- **Shields:** ignore any hit under the class threshold (torpedoes always count); beams 10%,
  HE 25%, AP 60% plus 20% straight to hull, torpedoes 200% plus 30% to hull. Shields regrow after
  20 seconds without a hit.
- **Damage control** repairs one damaged component at a time; a knocked-out component stays out
  for the battle. No hull repair mid-battle.
- **Bays:** while a carrier launches or recovers, its bay shields are down (30% more damage goes
  straight to the hull) and it is easier to see.
- **AA** picks torpedo-laden bombers first. Point defence shoots torpedoes within 3 km.
  Interceptors also kill torpedoes.
- **Torpedoes** run straight at the predicted point, home in when close, and hit whatever is in
  their path (friendly screens included).
- **Shades:** the cloak battery lasts 90 minutes. Lying still uses a quarter of it, and going faster
  than quiet speed uses three times as much. It only recharges with the cloak off. Firing or pinging
  makes noise that can give a blip. Destroyers, frigates and hunter corvettes hear cloaked ships
  close in and can ping, which shows everything nearby but gives away the pinger.
- **Jumping:** the ship stops dead while it charges (a sitting target), then leaves the battle.
- **Task organization (Jared's rules, my numbers):** one task group per capital ship, escorts needed:
  titan 4, capital 2, others 1. AA ships go to carriers first. Each task group has a core unit (.1,
  capital ship plus AA ships) and a screen unit (.2). Leftover escorts form a "light forces" group in
  units of up to 3 ships of the same size; each Shade gets its own. Duties (air defence, anti-stealth,
  strike) go to the best ship in the group. No task elements or air wing numbers yet.
- **Joint attack roles (auto):** carriers stay back; ships with torpedoes against cruiser-size or bigger
  make a torpedo run from spread bearings and fire at 55% of torpedo range; light ships with a ping
  spot from outside the target's guns; AA ships cover the leader; ships whose guns pass the target's
  shield threshold give gunfire; the rest are reserve and join once a member drops below half hull.
  If no member can hurt the target, the leader breaks off and says so.
- **Crew pushback:** refuse an attack when guns can't pass the shields and there are no torpedoes or
  aircraft, or when a shieldless light ship is sent at a capital ship without torpedoes. Adapt (engage
  from long range) when hull is under 25% or morale under 40%. A stop order under fire becomes quiet
  speed and weaving. Ships never ordered to stop still evade on their own when stopped and hit.
- **Admiral override:** a wing obeys with chance 35% + 55% x carrier morale (between 10% and 95%);
  every override costs the carrier 10% morale, obeyed or not.
- **Ranks:** captain = one ship, commodore = the flagship's task group, admiral = everything. Default admiral.
- **AA ships:** any class with an AA rating of 1.5 or more counts as an AA escort (AA cruiser, AA corvette).
- **Crew skill (Jared approved the recommendations Dec 17; all numbers in data/tuning.cfg):** skill_weight 0.75 (one grade up wins about 60%), grades cost 10% per grade above Regular, carriers held to 20 km/h while launching or recovering. Skill 0.5 changes nothing. It scales gun scatter, reload, repairs,
  AA damage, pilots (air combat, AA losses, bomber aim), sensor range and how often a captain re-thinks
  (2.6 to 6.8 s). Proposed grades: Green 0.2, Trained 0.4, Regular 0.5, Veteran 0.7, Elite 0.9.
- **AI doctrine level 2 (default):** focus fire, hunt carriers by back-tracking raids, massed strikes, full
  torpedo spreads, Shade standoff, destroyers finish a carrier with no bombers left. Level 1 = first build.
- **Fair turn order:** ships move, fire and take hits in a shuffled order each second (the first-listed ship
  used to win most equal duels).
- **Victory:** last side with ships in the battle wins. At the time limit, whoever lost the smaller
  share of their fleet (by points) wins.

## Numbers
All values are first guesses built from the archived roster numbers. I tuned them just far enough
that the counter tests pass. Current results, 12 seeds each:
- A lone battleship is sunk by a carrier's strike with few losses to the bombers (12/12).
- A battleship with two AA cruisers survives; the strikes lose about 70% of their bombers (12/12).
- A carrier caught inside battleship gun range dies within minutes (12/12).
- A battleship beats a heavy cruiser; cruiser shells are below the battleship's shield threshold (12/12).
- A Shade carrier-killer badly hurts a lone battleship (11/12) but is usually caught later when its battery runs out.
- A destroyer and frigate screen finds and kills the Shade before it hurts the battleship (12/12).
- A frigate and two destroyers given one joint order sink a heavy cruiser without loss; ordered one by
  one they also sink it but lose a ship (12/12 at least as good).

## Known weak spots
- The AI is simple: it scouts, strikes the most valuable target, screens its capital ships and runs
  Shades as ambushers. Task units now coordinate joint attacks; the AI side still doesn't use the jump to escape except when beaten.
- A heavy cruiser can't scratch a battleship at all (its shells are under the threshold). That may be too absolute.
- Results barely vary between seeds; most of the randomness is in shell scatter.

## Bomber tuning (2026-12-17, Jared: "bombers need to be tougher... more ordnance?")
- Finding: carrier-vs-battle-group battles were all draws because escort point defence shot down
  every air torpedo (21 of 21 in a traced game). Bomber toughness alone changed nothing.
- Change: bomber hp 30 -> 45, torpedoes per bomber 3 -> 4, air torpedo hp 3 -> 5 (data/classes.cfg).
- Result (arena, 40 battles each way): carrier group beats an equal battle group ~77% (was all draws),
  battle group loses ~40% of its points, carrier side loses 3-9%. A battleship with two AA cruisers
  still survives (10/12). Torpedo hp 8+ with these bombers breaks that counter.
- Carrier duels are still all draws (both air groups wipe each other out); separate fix.

## Torpedo speed (2026-12-18, Jared: "faster than a scout once launched")
- All torpedoes (air, long, heavy) now run at 700 km/h (scout 600). Was 250 / 140 / 120; the range plan had 90 km/h.
- Faster torpedoes cross the 3 km point-defence zone in ~15 s instead of ~45 s, so torpedo hp was lowered
  (air 5 -> 1.5, long 4 -> 0.8, heavy 5 -> 0.9) to keep the same kill share. Without that, a battleship with
  two AA cruisers died every time (0/12).
- Balance is unchanged: carrier group still wins ~75% vs a battle group, all 12 checks pass.
- Side effect: ships can't outrun or turn away from torpedoes any more. Ranges in km are unchanged, so a
  Shade's 60 km shot now arrives in ~5 minutes instead of ~25.

## Torpedoes: sprint, cold run, dodging (2026-12-18, Jared: long shots must leave time to manoeuvre; detection decides)
- Air torpedoes: 700 km/h all the way (a bomber's close drop can't be dodged).
- Ship torpedoes (long, heavy): 700 km/h launch sprint for 5 km, then a cold run at 140 / 120 km/h, then a 700 km/h
  terminal sprint once the seeker has the target. hp back to 4 / 5.
- The launch sprint is heard within 60 km (tuning sprint_heard_km); Shade heavy torpedoes are muffled (heard 8 km).
  After it, run_signature 0.35: seen ~5 km out, further by pickets (torp_track: destroyers 1.8, frigates/hunter corvettes 2.5).
- Crews who heard a spread reverse their sideways motion relative to the shooter (held 60 s per alarm) so they end up
  far from the aim point; crews who see a torpedo closing turn away from it (tuning torp_react_km 30, 0 = never).
- New check 16: three destroyers' 45 km shot at an alert battleship: 0 hits of 144; same shot at a crew that never
  reacts: ~80; 10 km shot at the alert ship: ~90.
- Side effect for Jared: two Shades now beat a battleship with one destroyer and one frigate about 2 times in 3
  (before: never). Counter check 6 (destroyer + frigate screen vs one Shade) still passes 12/12.

## Midway scale, first pass (2026-12-18, Jared approved Midway-scale numbers)
- New classes (first guesses): light_carrier (CVL, 22 craft, 150 pts), troop_transport (AP, unarmed, 60 pts),
  outpost (stand-in station: immobile, 96 craft, 24 heavy guns at 30 km, AA 3.0 at 16 km, shield 5,000, hull 8,000).
  No silos, exclusion field or capture yet.
- Carrier hangar now fills the approved 96 slots: interceptor 8, multirole 22, scout 2, bomber 16 (was 8), 128 air torps.
  With only 8 bombers a carrier could never sink a screened carrier (carrier duels were all draws).
- AA reach: AA cruiser 9 -> 14 km, battleship 9 -> 11 km. At 9 km bombers spent only ~1 km inside AA before their 8 km
  release, so even a single squadron sank a battleship with two AA cruisers.
- Counter check 2 is now "survives a one-squadron strike" (Jared: one bomber squadron is no real risk); new 2b: a full
  carrier air group breaks a battleship with two AA cruisers (Jared: only air cover saves it).
- AI: strikes put enemy carriers first; carriers scout until the enemy carriers are tracked; carrier groups close to
  ~280 km of a known enemy carrier.
- arena `midway [seeds] [hours]`: day one at Midway scale (defender 3 CV, 2 BB + Outpost; attacker 4 CV + CVL, 4 BB,
  transports). Latest 20 x 12 h: 6 attacker wins, 6 defender, 8 draws; attacker loses ~1.2 carriers, defender ~0.2;
  the Outpost is barely touched because the AI has no objective yet.
- Objectives (2026-12-18): AIController.takeObjective / holdObjective. Attackers' strikes rank the station right after
  carriers; their battle line goes for the station only once no enemy carrier is known; their carriers close on the
  station when no enemy carrier is known. Defenders' surface ships don't chase beyond 150 km of the station they
  hold (air strikes still reach out) and fall back on it when idle. Day one (20 x 12 h): defender 17, attacker 3;
  the Outpost was knocked out (or sunk) in 3 runs.
- Siege layer (2026-12-18): Comp::Stores (a station's supply silos); `station = 1` classes take every hull hit on a
  part (guns, bays, shield gen, silos; station_comp_hp 1500, hits x2.5); station AA follows its gun batteries.
  `supply = N` ships (new ammo_ship, 900; Outpost silos 1,500) rearm friendly ships within 15 km once a minute, only
  with no enemy ship within 100 km. A station whose silos survive rebuilds one wrecked part every 6 h. The AI sends
  ships low on torpedoes / air torpedoes / shells to the nearest supplier. arena `siege [seeds] [days]` runs the
  whole operation (attacker supply group 800 km out). Baseline, 10 runs: defence 10/10, attacker loses ~70%,
  Outpost untouched. The attacker AI is naive (no plan), which is the next step: the five attacker paths.

## Attacker plans for the siege (2026-12-18)
- arena `siege [seeds] [days] [plan]` and `midway ... [plan]`: 0 naive, 1 carrier knockout, 2 Shade ambush first,
  3 decoy and hammer (CVL + front battle group go forward as bait, main carriers hold strikes until the enemy has
  launched at the bait), 4 suppress the station (guns, bays, shield gen, silos in that order), then storm.
- Plans 1-4 share an attacker doctrine (my guesses): battle line rides with the carriers until released; gun ships
  never go within 45 km of a station whose guns work; carrier strikes only at carriers, capital ships or (plan 4,
  or once no enemy carrier is known) the station; strikes whose target ducks under the station's AA (range + 12 km)
  turn back.
- Found while tracing: the defender's carriers shelter beside the Outpost (inside its AA and its 96-craft CAP), and the
  Outpost's 300 km surface radar x carrier signature sees the attacking carriers at ~500 km from the first minute.
- Siege results (8 runs each, Midway scale): naive 0, carrier knockout 0, Shade ambush 0 (Shades die in the first
  2 h either way, so it plays like plan 1), decoy and hammer 2 of 8, suppress then storm 0 (loses 75% in ~2 days).
- Bigger attacker (MIDWAY_EXTRA_CV): +2 carriers: knockout 3 of 6, decoy 1 of 6. +4 carriers (8 CV + CVL):
  knockout 5 of 6 and decoy 5 of 6, Outpost out in about 2 days with ~11% attacker losses. Cliff edge, not a slope.
- Full results: arena-results/siege-plans.txt.

## Siege tools: jammers, radar-killers, overextension (2026-12-18, Jared's ideas)
- New `ew_destroyer` (DDE, 85 pts, 4 torps): radars within 180 km of it, or looking at any ship within 60 km of it,
  work at 40% range (two jammers: 34%). Every radar it jams gets a bearing (blip) on it. Check 17: the Outpost spots
  a carrier at ~420 km normally, ~170 km with a jammer escort.
- New `shade_artillery` (SA, 130 pts, cloak, no torpedoes, 12 anti-radiation missiles in salvos of 6, 10 min reload).
  `torp.arm`: 2,400 km/h, 280 km, hp 3, rides a radiating radar from launch; a hit wrecks that radar (Sensors
  Destroyed; ships don't repair it in battle, a station with silos rebuilds it in its 6 h cycle). It can fire at any
  radar it can hear (inside 1.2x that radar's reach). Fighters struggle to catch fast missiles (anti-torpedo work
  scales with (700/speed)^2). Check 18: one or two salvos wreck the Outpost radar.
- Stations keep backup radar arrays (wrecked radar = half range, not a fifth). Stations can no longer be sunk: hull
  stops at 2%, so the operation is decided by the four parts.
- Outpost station_comp_hp 1500 -> 5000 (each part now takes much more to wreck). Guess; see below.
- Attacker plan 6 "draw them out": bait goes forward (as plan 3); the main carriers hold until the Outpost is
  overextended (its carriers >170 km away or 24+ of its aircraft >150 km out), then strike the Outpost first.
- Defender doctrine `homeGuard` (arena env MIDWAY_HOMEGUARD): carriers stay within 100 km of the Outpost, 16 fighters
  stay home, decks only for carriers and capital ships (won't take the bait).
- Results (8 runs x 10 days, full file arena-results/siege-tools.txt): with the new tools the attacker swings from
  near-hopeless to winning. Decoy and hammer / draw them out win 8 of 8 in about 5 hours; a disciplined defender
  still loses 6 of 8 (about 2.7 days). Carrier knockout with tools: 2 of 8 over ~7.6 days (closest to even).
  The cause: once jammers delay the Outpost's warning and the bait pulls its air away, one full raid
  (~150 torpedoes) wrecks all four parts at once. Open question for Jared: how much should one unopposed raid do?

## History lessons build (2026-12-18, Jared decided 9 cards; plan doc https://claude.ai/artifact/GDxsnT2RkkogScpoVTvJ9U)
All numbers below live in `data/tuning.cfg` (or `data/classes.cfg` where noted) and can change without a rebuild.
- **Commanders.** Each AI side has a commander skill and a temperament (`commander <side> <grade> [aggressive|balanced|cautious]`
  in scenarios; `MIDWAY_CMD_D` / `MIDWAY_CMD_A` = `veteran,cautious` in the arena). Experienced = skill 0.6 or more (`experienced_at`).
- **Card 1, pickets.** An experienced base commander asks HQ for 3 picket pairs (frigate + destroyer) for an outer line 250 km
  out (`picket_km`, `picket_pairs`), on the threat axis and 35 degrees either side. The arena grants it before the attack
  (`MIDWAY_HQ=deny` refuses). Below 4-star rank the request is handled by the AI chain and only shows as a line in the feed.
  Pickets hold their post, fight light raiders and radar-killers within 70 km, and fall back on the station from gun ships
  and carriers, returning after 30 min.
- **Card 2, radar interception.** Experienced commanders vector patrolling fighters onto raids up to 160 km out (`vector_km`);
  green ones only fight what reaches 30 km. New order `orderVector` (recorded for replay).
- **Card 3, reports.** The AI reads a commander's plot, not the raw sensor picture. Ship contacts reach it after 1 to 3 min
  (distance to the nearest command ship), x6 under radio silence. Commanders below experienced ignore a lone ship contact
  until it is identified or tracked 15 min (`doubt_s`). Anything within 60 km of one of our ships is seen at once.
  Air contacts are not delayed (the air plot).
- **Card 4, temperament.** Chase radius x1.6 aggressive / x0.6 cautious; retreat threshold 25% / 50% of points left
  (35% balanced); carrier stand-off 224 / 336 km (280 balanced). Experienced defenders keep 16 fighters home and send only
  half their bombers at a non-carrier target far from the station while the enemy carriers are still unfound (may be bait).
- **Card 5, bay shield.** Lowering and raising each take 20 s (`bay_lower_s`, `bay_raise_s`). While open, 10% of a
  fighter's strafing fire goes into the bays (`bay_strafe_frac`), with a 0.4% chance per hit to knock the bays down a step.
  Strike escorts strafe a target carrier they find with its bays open. Experienced attackers launch at a carrier when they
  see a raid flying home to it (within 15 min, `bay_window_s`).
- **Card 6, repairs.** Tech multipliers: engines 1.5, sensors 3, guns 2, shield generator 4, bays 2, silos 1, yard 1.5.
  Ships: damage control time = class `repair_s` x tech. Station: each step (wrecked > damaged > working) takes 3 h x tech of
  yard work (`rebuild_base_h`), only with no enemy ship within 100 km and the silos intact. Working yard = 2 jobs, damaged
  = 1, wrecked = none. Experienced: worst damage first, in order yard, shields, guns, bays, sensors, silos; green: in the
  order things broke. The repair yard is a new station part (hits can land on it).
- **Card 7, convoys.** Arena `MIDWAY_CONVOY=near` (every 2 days) or `isolated` (every 5 days): an ammunition ship with
  16 replacement fighters and 2 destroyers, from 300 km west. Cargo goes into the silos and hangar up to the class maximum;
  then the convoy goes home and jumps out. Convoy ships don't count in a side's starting points. Attacker convoys: not built.
- **Card 8, garrison.** Outpost garrison 1,500 (`classes.cfg`), 300 per section (guns, bays, shield gen, silos, yard).
  Each time a part is knocked down a step, 5% of that section's troops die (`bombard_kill`). Marines: 40 per capital ship,
  20 per cruiser, 300 per troop transport. They land only from within 5 km once the station's guns are wrecked, on the
  weakest section. Fight once a minute: each side loses 0.002 x the other's numbers, defenders x2 (`board_rate`,
  `defend_mult`). A taken section is wrecked for the defender and can't be repaired; survivors push on. All 5 held = captured.
- **Card 9, hunting.** Experienced attackers send small strikes (4 bombers + 8 fighters, or 8 fighters) at enemy light ships
  between the station's AA and 400 km out (`hunt_km`), one per carrier every 10 min, before the main blow.
- **Raid limit (Jared 2026-12-18, card "Raid wrecks only its target").** A raid's hits on the Outpost go to its aimed part
  (else the first part it hits). After it has wrecked `raid_parts` = 2 parts, further hits on parts do nothing for
  `raid_lock_s` = 600 s; the next parts need another raid. Bait-plan attackers keep raiding the Outpost once a part is down.
  Tested (plan 6 + jammers + radar-killers, convoys every 2 days): 1 part per raid = attacker 0 of 8 vs a veteran defender;
  2 parts = veteran vs veteran 1 of 4, green attacker vs veteran 3 of 6; 3 parts = 1 of 4 and 4 of 6.
  Open: a veteran attacker does no better than a green one. Its own habits (picket hunting, early belief in reports)
  don't help it yet. Picket hunting moved to destroyers and the bait group, since carrier strikes gave the carriers away.
- **Veteran attacker fixes (2026-12-19).** A veteran attacker was winning less often than a green one (1 of 14 vs about 10
  of 16, veteran defender, plan 6 + jammers). Switching each veteran habit on alone found the causes, now fixed:
  radar vectoring sent fighters at any raid nearby (now only raids heading at the guarded ship); plans treated a doubtful
  carrier contact as found (now only confirmed carriers count); picket hunting spent bombers (now fighters only); the
  16-fighter reserve starved the attacker's escorts (now kept by defenders only). Destroyers screening a carrier no longer
  hunt. New knobs: `hunt_ship_km` 80, `doubt_expert` 0 (test switch). Same 16 sieges: veteran attacker 7 of 16, green
  10 of 16. Gap narrowed but a veteran still does no better than green; next guess is that caution (bait spotting,
  waiting for confirmation) costs the attacker the early raid that wins most sieges.
  Follow-up 2026-12-19: switching off picket hunting (7 of 16) or bay-window strikes (8 of 16) changed nothing. Over 32
  sieges the veteran attacker wins 44% and green 58%, a gap about the size of chance. Experience now neither helps nor
  clearly hurts the attacker; making it help needs a new veteran skill (e.g. timing the raid to a defender's overreach).
- **Skill in every hit (Jared 2026-12-19).** "A veteran would know where to hit a target ... and would have more luck at
  making sure non critical spots were vulnerable." Every hit on a ship or station is scaled by both crews' skill:
  damage x (1 + skill_hit*(attacker-0.5)) x (1 - skill_guard*(target-0.5)), and the chance of hitting a part (or part
  damage on a station) x (1 + skill_crit*(attacker - target)). Attacker = the firing ship or squadron (pilots take their
  carrier's skill). Knobs in tuning.cfg: skill_hit 0.3, skill_guard 0.3, skill_crit 1.0 (all 0 = old rule). Ship
  duels: veteran vs green 79% -> 85%, veteran vs regular 62% -> 66%. Arena MIDWAY_CREW_D/A sets crew grade in sieges.
  Sieges (plan 6 + jammers, near convoys, defender veteran commander + crews): veteran attacker fleet 5 of 16, green
  attacker fleet 0 of 16. Experience now pays for the attacker, and the defender keeps its edge.
  Size ladder (arena `ladder`, results arena-results/skill-ladder.txt): veteran beats green 87-100% for frigates,
  destroyers and battle lines, 73% cruisers, 63-68% light craft, Shades and carriers. Light-carrier mirrors are all
  draws (the CVL carries no bombers), carrier mirrors are ~1/3 draws, and carrier group vs battle group is 100% for the
  carrier side whatever the grades (was ~77% on 2026-12-17): flagged for Jared.
- **Test farm (Jared 2026-12-19).** `tools/farm/farm.py` (Python stdlib) runs sweep files (`sweeps/*.sweep`: set/vary
  lines x seeds) standalone or as master over workers on the home network (`run --listen`, `worker host:port`).
  Workers pull one job per free slot; fingerprint check of engine sources + data dirs; dropped jobs requeued; rows
  tagged by node. Thermal (`--temp-max`): one slot fewer per 30 s at/above the limit, one more after 60 s 5 C below;
  still hot on one slot for 60 s = THERMAL ERROR, no more jobs. Health line (CPU/GPU temp, VRAM, load, free RAM,
  clock, slots) every 60 s, on by default (`--no-health`). Arena writes one CSV row per run when SF_CSV is set.
  Same seeds give identical rows on master and worker (tested).
  Farm upgrades (2026-12-19): master starts workers over SSH from a nodes file (`--nodes sweeps/nodes.example.cfg
  --advertise <LAN ip>`): each node's dedicated clone moves to the master's commit, builds, passes `farm.py check`
  (load, no llama-server/ollama, not already warm, right commit) or is skipped with the reason; nodes stop with the
  master. Every joining worker plays a golden seed (siege 1 1 6, seed 0) that must match the master byte for byte.
  Result rows carry a job key and are flushed per job; `--append` resumes a sweep. Two thermal limits: `--temp-soft`
  (default hard - 4) sheds 1 slot / 10 s, `--temp-max` sheds 2; still >= hard on 1 slot for 60 s = THERMAL ERROR.
  Workers send health on a timer; health also logged to <out>.health.csv. Early time estimate after 8 jobs.
- **Views and voices (coordinator brief, Jared approved 2026-12-19).** Six features that only change what is
  shown or said, never the battle: commander name and temperament tags, intent notes on orders (`// why`),
  per-side stop lists (`stopon`), chatter levels (full/key/terse), captain line banks (`data/lines.cfg`, picked
  with the reporter's own dice), and a JSON side view plus JSON orders for the coming engine service.
  Guesses: Key and Terse keep events of priority 2 and up (the "worth stopping for" line the console already
  uses); a refusal or adaptation line always quotes the crew's real reason; the starter line bank is 6-9 lines per
  moment in an original naval voice; a stop list pauses only where the clock may pause anyway (live, `until`), so
  `run`, `step` and replays are never interrupted; `autopause off` turns stop lists off too. The JSON uses spans
  for positions, like the console. Proof that outcomes didn't move: counter tests pass, golden seed hash
  1e84502feea08402 unchanged, and the example sweep (32 runs) is byte-identical to main apart from the node column.
- **Veteran defender's picket screen (Jared 2026-12-19, farm-tested).** Measured on 96 siege seeds (EW on, regular
  crews): a veteran defender commander lets the attacker win 50% against 20% for a regular one, and almost all of that
  is the picket screen (screen off: 25%). Three fixes were tried as tuning knobs (`picket_jam_recall`,
  `picket_cover_km`, `picket_pairs`, all off/unchanged by default): jammed pickets falling back, posts inside the
  station's cover, and a single pair. None beat today's screen (one pair: 51%), so the defaults are unchanged.
  Guess at the cause, untested: even one far picket's sightings draw the veteran's strikes onto distant escorts and
  radar-killers. Pickets are rarely inside a jammer's own range, so jam recall seldom triggers. Results:
  arena-results/picket-fix-summary.txt.
- **Commander edge levers (Jared 2026-12-19, farm-tested).** Jared: an experienced crew and commander should have a
  serious advantage; a green side should almost never win a major assault on a veteran one of similar size. Four
  tuning keys, all off by default, each scaled by commander grade (regular 0, veteran +1, green -1.5): `cmd_lift`
  (leadership: crew skill lift), `cmd_jam_resist`, `cmd_deck`, and `strike_leash_km`/`strike_keep_frac`.
  Leadership +0.2 meets both targets with jamming on (green attacking veteran 0/32, veteran attacking green 27/32)
  and leaves regular vs regular unchanged; the others add nothing measurable and the leash backfires.
  Results: arena-results/commander-edge-summary.txt.
- **Commander hunches, crew report errors, gut roll (Jared 2026-12-19, farm-tested).** All tuning keys, off by default.
  Contacts now carry the class the crews reported (`Contact::cls`); AI decisions and the text/JSON views read it.
  `report_err` makes first reports name a lookalike class (more often from green crews), corrected by a close look or a
  veteran crew. `hunch_skill` gives hidden rolls on the commander's own dice: "too small, a distraction" (hold the deck
  home), "too quiet" (more cover, scouts down the approach), and a gut roll on each new report (a veteran may doubt a
  wrong report or read it right; a green one may doubt a good one). Staff notes (XO, Intelligence) speak them from new
  line-bank moments. In sieges: the distraction hunch hurts veterans, "too quiet" never fires, report errors barely
  move results. Leadership lift is still what works. Results: arena-results/hunches-and-reports-summary.txt.
  Not yet: a player's own side also acts on its hunches when its crews run on their own judgement.

## Weapons rules v2 (2026-12-20; tentative for a test, then Jared made them the default the same day)
- Now in data/ (the default). data-classic/ holds the old rules (wv2 = 0) for A/B runs. Test "full carrier strike breaks BB + 2 AA" now needs 40% (Jared: about 50/50).
- All behind `wv2` in tuning.cfg; only `data-tentative/` turns it on. With `data/` results are byte-identical to before (ladder + siege checked).
- Source: Claude Doc "Weapons comparison and balance scale" https://claude.ai/artifact/WpPfk1qjUDacn9hmVqxfsW
- Torpedoes: air 175 (0.5 T), long 350 (1 T), heavy 440 (1.25 T). Capital ships soak torpedoes with `torp_armor` (BB 0.65, CV 0.67, CA 0.63, CVL/AA 0.57, Shade 0.33), giving about BB 20 T, CV 12, CA 9, AA 7, DD 2.
- Heavy bomber hp 90. Destroyer escort gets destroyer guns (4 x 30). Shade hunter and artillery lose their guns (one hull).
- Shield shells: DE 8 T (block, 80% of hits land on it; own shield halves past half), AA cruiser 6 T (AA falls with it, floor 25%). Threshold 30.
- Power: shields regrow only with guns silent for 30 s: full when stopped, 25% at quiet speed, none faster. The AI does not yet stop on purpose to recharge.
- Jinking: target's sideways thrust (`jink_g`, BB 0.5 g ... gunboat 1.3 g) adds one shared lateral miss per salvo, sigma = a t^2 / 4, scaled by both crews' skill. None when stopped.
- Small shells under a shield threshold: 1% per hit to wreck sensors or guns. AP vs destroyers and smaller x0.5. Shields down + heavy hit: 0.5% magazine kill. Fighters strafing a cruiser+ with shields down: 2% per hit to wreck guns/sensors/engines, hull damage x0.1; wrecked guns cut ship AA.
- Measured (8 one-on-one duels each): BB vs BB hit rate 86% -> 15% (9.5% at 30-35 km, 34% at 15-20 km), duel ~27 min; BB vs DD 23% -> 2.5%.
- counter_tests with data-tentative: all pass except "full carrier strike breaks BB + 2 AA cruisers" 7/12 (needs 60%), close to Jared's 50/50.
- Not built: secondary battery, carrier bays as a share, spare-shell refits, AI stopping to recharge, escort interposing.

## Weapons follow-ups (2026-12-20; Jared said go; each is a tuning switch. 2026-12-21 Jared: all ON in data/ except secondary)
With every switch off, results are byte-identical to the rules before them. `sweeps/data-variants/wf-*` switch them on
one at a time (`wf-all` = all five); `sweeps/weapons-followups.sweep` is the farm A/B.
- `secondary = 1`: secondary battery (class keys `sec_*`). Battleship and carrier: 8 destroyer-class guns, 30 dmg, every
  12 s, to 18 km. Heavy cruiser: 4 small cannons, 20 dmg, every 10 s, to 12 km. None on AA cruisers, destroyers or
  smaller. Fires HE on its own at the nearest destroyer or smaller, never at a cruiser or bigger; shares fire control
  with the main battery (out when guns are wrecked, slow when damaged). Adds a little AA (`sec_aa`: BB/CV 0.1, CA 0.05).
  Guess: with it on, the "full carrier strike breaks a battleship with two AA cruisers" check fell to 4/12 (needs 5/12);
  at `sec_aa = 0` it was 6/12. 12 seeds, so this is near the line rather than a clear break.
- `bay_share = 1`: a part hit on a carrier's bays wrecks one bay on the face that was hit (port or starboard, judged
  from where the attacker was); each face holds half the bays. Launch rate uses the bays left. Damage control brings
  bays back one at a time. A Shade salvo from one side leaves a fleet carrier (4 bays) with 2.
- `recharge_ai = 1` (needs wv2): with shields under 30% and no known enemy ship within 45 km or aircraft/torpedo within
  30 km, the captain stops so the shields can regrow; gets under way at 90% or as soon as something closes.
- `interpose = 1`: a shield-wall escort (shell kind "block") within 12 km of a carrier steers onto the track of a
  torpedo closing on it, ~2 km out from the carrier. While it does, its shell faces the hit (cover 100%) and it catches
  torpedoes 0.3 km further out. The siege fleets have no destroyer escorts, so the sweep adds two per side (MIDWAY_DE).
- `shell_refit = 1`: spare shell modules (`shell_spare_t`: AA cruiser and destroyer escort 1 T, ammunition ship 3 T;
  Titan 16 T when it exists). Drones fit 0.5 T an hour, only with no enemy within 100 km: own spares first, then an
  ammunition ship alongside, then a station with a working yard (unlimited).

## Space terrain (Jared 2026-12-21, decisions log item 19)

Proposal: https://claude.ai/artifact/6BKKwi1N4DKvS31BzftC8r. Every number is a first guess in `data/terrain.cfg`.
- Decided by Jared: debris fields come from wrecks, blind sensors through them, slightly damage shields of ships
  inside, and last the whole engagement unless ships drive through and wear them down by taking the damage.
- Debris is OFF by default (`debris = 0`) so today's results stay identical until the farm A/B shows what it changes.
- Guess: ship safe speeds in asteroid fields are 15/18/22 km/h (capital/cruiser/escort), not the proposal's 60/100:
  the sim's ships cruise at 25-40 km/h, so the proposal's numbers would never bite. Craft 300 km/h.
- Guess: captains hold safe speed in asteroid fields and slow 3 km before entering, except while attacking, dodging,
  evading or covering a carrier; then they keep speed and take rock damage. Pilots always slow down.
- Guess: rock and wreckage count as hits (shields don't regrow under them); radiation just stops regrowth.
- Guess: radiation "torpedo hit chance x0.6" is done as seeker range and turn rate x0.6 for torpedoes inside the
  zone or aimed at a ship inside it.
- Guess: orders garbled by radiation are lost (the captain says "say again"); a newer order replaces one still on
  its way but keeps its arrival time. The garble roll uses a hash of seed, ship and time, so replays match.
- Guess: lanes are known to the station's side, and to the enemy once it has identified the station.
- Guess: captains on a move order steer around debris and radiation zones (unless going into one on purpose) and
  use known lanes in and out of an asteroid field. Attack and follow orders don't path-find.
- Guess: a nebula hides a cloaking ship (x0.5 on radar and hearing against it) and doubles jamming (factor squared);
  craft inside are half-blind (x0.3). Open question for Jared: ban craft from nebulae instead (setting doc says
  "no flying")?
- Guess: placed debris (scenario `zone debris`) has the mass of a cruiser wreck (500).
- Open question for Jared: in a multi-day siege, should debris thin between engagements? Today it stays until worn.

## Coast guns (Jared 2026-12-24, outpost test; tuning `coast_guns`, off by default)
- Guess: 50 km reach, one 900-damage shell per barrel every 2 minutes, 40 rounds a battery, 120 degree arc, 3 degrees a
  minute for the whole station. A battery takes as much damage to wreck as any other station part.
- Guess: the gun crews' section covers the batteries, so boarders who take the main guns silence them too.
- Guess: marines can't land while a working battery covers their way in (Jared has not decided this yet).
- Guess: batteries want big ships, transports and anything stopped; they leave small moving ships alone beyond 25 km.

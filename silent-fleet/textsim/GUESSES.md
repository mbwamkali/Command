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

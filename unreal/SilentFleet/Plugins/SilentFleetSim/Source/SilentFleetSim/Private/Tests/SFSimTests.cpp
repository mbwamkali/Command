// Run in the editor (Session Frontend > Automation, filter "SilentFleet") or headless:
//   UnrealEditor-Cmd SilentFleet.uproject -nullrhi -ExecCmds="Automation RunTests SilentFleet" -TestExit="Automation Test Queue Empty" -unattended
#include "Misc/AutomationTest.h"
#include "SFSimSession.h"

#include "sf/menu.hpp"
#include "sf/world.hpp"
#include "console.hpp"
#include "table.hpp"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
	FString ToF(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
	const sf::Ship* FirstOwn(const FSFSimSession& S, const char* Abbrev)
	{
		for (const sf::Ship& Sh : S.World()->ships)
			if (Sh.side == S.PlayerSide && Sh.alive() && Sh.cls->abbrev == Abbrev) return &Sh;
		return nullptr;
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFFirstContactHour, "SilentFleet.Sim.FirstContactHour",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSFFirstContactHour::RunTest(const FString& Parameters)
{
	FSFSimSession Session;
	FString Error;
	if (!TestTrue(TEXT("First Contact loads: ") + Error, Session.Load(TEXT("first_contact"), Error))) return false;

	const FString Answer = Session.Exec(TEXT("move bb1 3 0"));
	TestFalse(TEXT("The battleship answers a move order"), Answer.IsEmpty());

	int32 LogLines = 0;
	for (int32 i = 0; i < 3600 && !Session.World()->result().over; ++i)
		if (Session.Step() >= 0) ++LogLines;

	TestTrue(TEXT("An hour of battle time ran"), Session.World()->time() >= 3600.0 || Session.World()->result().over);
	TestTrue(TEXT("Crews reported something"), LogLines > 0);

	const sf::TableFrame F = Session.Table()->frame(5.0);
	std::set<std::string> Hulls; bool Unique = true, Labelled = true;
	for (const sf::TableMarker& M : F.markers)
	{
		if (!M.v.own || M.v.kind != sf::ObjKind::Ship) continue;
		Unique &= Hulls.insert(M.label).second;
		Labelled &= !M.typeCode.empty() && !M.label.empty();
	}
	TestTrue(TEXT("Own ships have unique hull numbers"), Unique);
	TestTrue(TEXT("Own ships have type codes and labels"), Labelled);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFSpeakerNames, "SilentFleet.Sim.SpeakerNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Crew answers name the speaker the way the table labels the ship ("BB-1 Resolute"), not by raw callsign.
bool FSFSpeakerNames::RunTest(const FString& Parameters)
{
	FSFSimSession Session; FString Error;
	if (!TestTrue(TEXT("First Contact loads: ") + Error, Session.Load(TEXT("first_contact"), Error))) return false;
	const sf::Ship* BB = FirstOwn(Session, "BB");
	if (!TestNotNull(TEXT("Player has a battleship"), BB)) return false;
	const FString Want = ToF(Session.Table()->hullNumber(BB->id) + " " + BB->name);
	const FString Answer = Session.Exec(ToF("move " + BB->callsign + " 3 0"));
	TestTrue(TEXT("Answer starts with hull number and name: ") + Answer, Answer.StartsWith(Want));
	TestFalse(TEXT("Answer does not lead with the raw callsign"), Answer.StartsWith(ToF(BB->callsign + ":")));
	const sf::TableFrame F = Session.Table()->frame(5.0);
	TestTrue(TEXT("Plot log carries the same answer"), F.log && !F.log->empty() && ToF(F.log->front().text).StartsWith(Want));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFMenuOrders, "SilentFleet.Sim.MenuOrdersUnderstood",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Every order the table's menu offers (ship, unit and task group scope) is one the crews understand.
bool FSFMenuOrders::RunTest(const FString& Parameters)
{
	FSFSimSession Probe; FString Error;
	if (!TestTrue(TEXT("First Contact loads: ") + Error, Probe.Load(TEXT("first_contact"), Error))) return false;
	const sf::World& W = *Probe.World();
	const int Side = Probe.PlayerSide;
	std::vector<std::pair<sf::Selection, std::string>> Picks; std::set<int> Groups; std::string OtherShip;
	for (const sf::Ship& Sh : W.ships)
	{
		if (Sh.side != Side || !Sh.alive()) continue;
		OtherShip = Sh.callsign;
		sf::Selection One; One.ships.push_back(Sh.id); Picks.push_back({One, Sh.callsign});
		for (const sf::Group* G = W.group(Sh.unit); G; G = W.group(G->parent))
			if (Groups.insert(G->id).second) { sf::Selection GS; GS.group = G->id; Picks.push_back({GS, G->name}); }
	}
	int32 Tried = 0;
	for (const auto& [Sel, Spec] : Picks)
		for (const sf::MenuItem& It : sf::menuFor(W, Side, Sel, Probe.GetConsole()->rank))
		{
			std::string Target;
			if (It.target == sf::TargetKind::Point) Target = "3 0";
			else if (It.target == sf::TargetKind::OwnShip) Target = OtherShip;
			else if (It.target != sf::TargetKind::None) continue; // contacts and members need a battle under way
			const std::string Cmd = It.verb + " " + Spec + (It.arg.empty() ? "" : " " + It.arg) + (Target.empty() ? "" : " " + Target);
			FSFSimSession Fresh;
			if (!Fresh.Load(TEXT("first_contact"), Error)) { AddError(Error); return false; }
			const FString Answer = Fresh.Exec(ToF(Cmd));
			++Tried;
			TestTrue(ToF("'" + Cmd + "' is understood: ") + Answer, !Answer.IsEmpty() && !Answer.Contains(TEXT("I don't follow")));
		}
	TestTrue(TEXT("The menu offered a real set of orders"), Tried > 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFDeterministic, "SilentFleet.Sim.SameOrdersSameBattle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Two runs with the same scenario and the same orders end in the same place (needed for replays and saves).
bool FSFDeterministic::RunTest(const FString& Parameters)
{
	FSFSimSession A, B; FString Error;
	if (!TestTrue(TEXT("Run A loads"), A.Load(TEXT("first_contact"), Error))) return false;
	if (!TestTrue(TEXT("Run B loads"), B.Load(TEXT("first_contact"), Error))) return false;
	for (int32 i = 0; i < 1800; ++i)
	{
		if (i == 60) { A.Exec(TEXT("move bb1 3 0")); B.Exec(TEXT("move bb1 3 0")); }
		if (i == 600) { A.Exec(TEXT("speed bb1 flank")); B.Exec(TEXT("speed bb1 flank")); }
		A.Step(); B.Step();
	}
	bool Same = A.World()->ships.size() == B.World()->ships.size();
	for (size_t i = 0; Same && i < A.World()->ships.size(); ++i)
	{
		const sf::Ship& X = A.World()->ships[i]; const sf::Ship& Y = B.World()->ships[i];
		Same = X.pos.x == Y.pos.x && X.pos.y == Y.pos.y && X.hull == Y.hull && X.shield == Y.shield;
	}
	TestTrue(TEXT("Both runs match after 30 minutes"), Same);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFFoldEscorts, "SilentFleet.Sim.EscortsFoldIntoLeader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Zoomed out, escorts fold into their leader's marker; zoomed in, every ship stands alone.
bool FSFFoldEscorts::RunTest(const FString& Parameters)
{
	FSFSimSession Session; FString Error;
	if (!TestTrue(TEXT("First Contact loads"), Session.Load(TEXT("first_contact"), Error))) return false;
	const sf::TableFrame Far = Session.Table()->frame(50.0);
	int32 Folded = 0; bool LeadersValid = true;
	for (const sf::TableMarker& M : Far.markers)
	{
		if (!M.v.own || M.v.kind != sf::ObjKind::Ship || M.foldedInto < 0) continue;
		++Folded;
		bool Found = false;
		for (const sf::TableMarker& L : Far.markers) if (L.v.id == M.foldedInto && L.foldedInto < 0 && !L.foldedTypes.empty()) Found = true;
		LeadersValid &= Found;
	}
	TestTrue(TEXT("Some escorts fold when zoomed out"), Folded > 0);
	TestTrue(TEXT("Each folded escort points at a leader that lists it"), LeadersValid);
	const sf::TableFrame Near = Session.Table()->frame(0.0);
	int32 NearFolded = 0;
	for (const sf::TableMarker& M : Near.markers) if (M.foldedInto >= 0) ++NearFolded;
	TestEqual(TEXT("Nothing folds with fold distance 0"), NearFolded, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFWeaponsFire, "SilentFleet.Sim.WeaponsFireSeen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// The table gets what the zoom-in effects draw: shells in flight and hits (Cruiser Clash), AA fire at squadrons (First Contact).
bool FSFWeaponsFire::RunTest(const FString& Parameters)
{
	struct FCount { int64 Shells = 0, Hits = 0, Flak = 0; bool bOwnShell = false; };
	auto Run = [&](const TCHAR* Scenario, double Seconds) -> FCount
	{
		FCount C; FSFSimSession Session; FString Error;
		if (!TestTrue(FString(TEXT("Loads ")) + Scenario, Session.Load(Scenario, Error))) return C;
		Session.World()->sides[Session.PlayerSide].ai = true;
		while (Session.World()->time() < Seconds && !Session.World()->result().over)
		{
			Session.Step();
			const sf::TableFrame F = Session.Table()->frame(0.0);
			C.Shells += F.shells.size(); C.Hits += F.impacts.size(); C.Flak += F.flak.size();
			for (const sf::TableShell& S : F.shells) C.bOwnShell |= S.own;
		}
		return C;
	};
	const FCount Guns = Run(TEXT("cruiser_clash"), 1800.0);
	TestTrue(TEXT("Cruiser Clash: shells in flight"), Guns.Shells > 0);
	TestTrue(TEXT("Cruiser Clash: our own guns fire too"), Guns.bOwnShell);
	TestTrue(TEXT("Cruiser Clash: hits land"), Guns.Hits > 0);
	const FCount Air = Run(TEXT("first_contact"), 4200.0);
	TestTrue(TEXT("First Contact: AA fire at squadrons"), Air.Flak > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFAirDefence, "SilentFleet.Sim.AirDefenceSeen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

// Air defence mix (tuning aa_mix): the table gets AA missiles in flight and the AA cruiser's missile count (Carrier Duel).
bool FSFAirDefence::RunTest(const FString& Parameters)
{
	FSFSimSession Session; FString Error;
	if (!TestTrue(TEXT("Loads carrier_duel"), Session.Load(TEXT("carrier_duel"), Error))) return false;
	if (Session.World()->db().tuning.aa_mix <= 0) { AddInfo(TEXT("aa_mix is off in this data: nothing to check")); return true; }
	for (auto& Sd : Session.World()->sides) Sd.ai = true;
	int64 Missiles = 0; int32 MaxSams = 0, MinLeft = 1 << 30;
	while (Session.World()->time() < 4 * 3600.0 && !Session.World()->result().over && (Missiles == 0 || MinLeft >= MaxSams))   // until our own cruiser has fired (the enemy may fire first)
	{
		Session.Step();
		const sf::TableFrame F = Session.Table()->frame(0.0);
		Missiles += F.missiles.size();
		for (const sf::TableMarker& M : F.markers) if (M.samsMax > 0) { MaxSams = FMath::Max(MaxSams, M.samsMax); MinLeft = FMath::Min(MinLeft, M.samsLeft); }
	}
	TestTrue(TEXT("Carrier Duel: AA missiles in flight"), Missiles > 0);
	TestTrue(TEXT("Carrier Duel: own AA cruiser shows its missile load"), MaxSams > 0);
	TestTrue(TEXT("Carrier Duel: missiles left fall as they fire"), MinLeft < MaxSams);
	return true;
}

#endif

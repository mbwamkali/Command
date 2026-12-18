// Run in the editor (Session Frontend > Automation, filter "SilentFleet") or headless:
//   UnrealEditor-Cmd SilentFleet.uproject -nullrhi -ExecCmds="Automation RunTests SilentFleet; Quit" -unattended
#include "Misc/AutomationTest.h"
#include "SFSimSession.h"

#include "sf/world.hpp"
#include "table.hpp"

#include <set>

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

#endif

// The table as a client of sf-service (2026-12-23). Starts textsim/build/sf-service on a spare port, connects the way
// the game does with -SFService, and checks the picture, fog of war, menus, a typed order and the shared clock.
// Skipped (with a warning) when sf-service hasn't been built: cmake -B build && cmake --build build in silent-fleet/textsim.
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "SFRemoteSession.h"
#include "SFSimSession.h"

#include "remote.hpp"
#include "table.hpp"

#include <string>

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFServiceTable, "SilentFleet.Service.TableOverSocket",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSFServiceTable::RunTest(const FString& Parameters)
{
	const FString TextSim = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../../textsim")));
	const FString Exe = FPaths::Combine(TextSim, TEXT("build/sf-service"));
	if (!FPaths::FileExists(Exe)) { AddWarning(TEXT("sf-service not built, skipping: ") + Exe); return true; }
	const int32 Port = 7391;
	const FString Args = FString::Printf(TEXT("\"%s\" --data \"%s\" --port %d"),
		*FPaths::Combine(TextSim, TEXT("data/scenarios/first_contact.scn")), *FPaths::Combine(TextSim, TEXT("data/classes.cfg")), Port);
	FProcHandle Proc = FPlatformProcess::CreateProc(*Exe, *Args, false, true, true, nullptr, 0, *TextSim, nullptr);
	if (!TestTrue(TEXT("sf-service starts"), Proc.IsValid())) return false;

	FSFRemoteSession R; FString Error; bool bConnected = false;
	for (int32 Try = 0; Try < 50 && !bConnected; ++Try) { bConnected = R.Connect(FString::Printf(TEXT("127.0.0.1:%d"), Port), -1, 5.f, Error); if (!bConnected) FPlatformProcess::Sleep(0.1f); }
	if (TestTrue(TEXT("connects to the service: ") + Error, bConnected))
	{
		const sf::TableFrame& F = R.Frame();
		int32 BB = -1; bool bEnemyNamed = false;
		for (const sf::TableMarker& M : F.markers)
		{
			if (M.v.own && M.label == "BB-1") BB = M.v.id;
			if (!M.v.own && (M.subLabel == "Far Lantern" || M.subLabel == "Quiet Mercy")) bEnemyNamed = true;
		}
		TestTrue(TEXT("the table picture has BB-1"), BB >= 0);
		TestFalse(TEXT("fog of war: no enemy ship names"), bEnemyNamed);
		TestTrue(TEXT("the plot log came with it"), F.log != nullptr);   // empty at t=0: nothing has happened yet

		sf::RemoteMenu M;
		TestTrue(TEXT("the service sends BB-1's order menu"), R.Menu(BB, TEXT("ship"), M) && M.items.size() > 3);
		TestTrue(TEXT("the task unit menu too"), R.Menu(BB, TEXT("unit"), M) && M.title.rfind("TU ", 0) == 0);

		const FString Answer = R.Exec(TEXT("speed bb1 flank"));
		TestTrue(TEXT("a typed order is answered under the hull number: ") + Answer, Answer.Contains(TEXT("BB-1")));
		for (int32 I = 0; I < 50 && !(R.Frame().log && R.Frame().log->size() > 0); ++I) { R.Poll(); FPlatformProcess::Sleep(0.02f); }
		TestTrue(TEXT("the answer reached the plot log"), R.Frame().log && R.Frame().log->size() > 0);

		R.SetRate(600.f);
		const double Until = FPlatformTime::Seconds() + 10.0;
		while (R.Time() < 1200.0 && FPlatformTime::Seconds() < Until) { R.Poll(); FPlatformProcess::Sleep(0.02f); }
		R.SetRate(0.f);
		TestTrue(FString::Printf(TEXT("the service clock ran (t=%.0f)"), R.Time()), R.Time() >= 1200.0);
		TestEqual(TEXT("digest looks like a state fingerprint"), R.Digest().Len(), 16);
		R.Close();
	}
	FPlatformProcess::TerminateProc(Proc, true);
	FPlatformProcess::WaitForProc(Proc);
	FPlatformProcess::CloseProc(Proc);
	return true;
}

#endif

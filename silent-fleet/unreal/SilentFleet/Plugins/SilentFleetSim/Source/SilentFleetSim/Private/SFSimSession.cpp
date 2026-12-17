#include "SFSimSession.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "sf/battle.hpp"
#include "sf/scenario.hpp"
#include "sf/world.hpp"
#include "table.hpp"

#include <cstdlib>
#include <sstream>

DEFINE_LOG_CATEGORY_STATIC(LogSilentFleet, Log, All);

namespace
{
	bool ReadUtf8(const FString& Path, std::string& Out)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) return false;
		FTCHARToUTF8 Conv(*Text);
		Out.assign(Conv.Get(), Conv.Length());
		return true;
	}
	FString ToF(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
}

FSFSimSession::FSFSimSession() = default;
FSFSimSession::~FSFSimSession() = default;

FString FSFSimSession::DataDir()
{
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SilentFleetSim")))
		return FPaths::Combine(Plugin->GetBaseDir(), TEXT("Data"));
	return FPaths::Combine(FPaths::ProjectPluginsDir(), TEXT("SilentFleetSim"), TEXT("Data"));
}

bool FSFSimSession::Load(const FString& Scenario, FString& Error)
{
	Battle.Reset(); TableView.Reset(); Sim.Reset(); Db.Reset();
	const FString Dir = DataDir();
	std::string Classes, Tuning, ScenarioText, Err;

	if (!ReadUtf8(FPaths::Combine(Dir, TEXT("classes.cfg")), Classes)) { Error = TEXT("Cannot read ") + FPaths::Combine(Dir, TEXT("classes.cfg")); return false; }
	Db = MakeUnique<sf::ClassDB>();
	if (!Db->loadText(Classes, "classes.cfg", Err)) { Error = ToF(Err); return false; }
	if (ReadUtf8(FPaths::Combine(Dir, TEXT("tuning.cfg")), Tuning)) Db->tuning.loadText(Tuning, "tuning.cfg", Db->warnings);
	for (const std::string& W : Db->warnings) UE_LOG(LogSilentFleet, Warning, TEXT("%s"), *ToF(W));

	const FString ScnPath = FPaths::Combine(Dir, TEXT("scenarios"), Scenario + TEXT(".scn"));
	if (!ReadUtf8(ScnPath, ScenarioText)) { Error = TEXT("Cannot read ") + ScnPath; return false; }
	Sim = MakeUnique<sf::World>(*Db);
	sf::ScenarioExtras Extras;
	if (!sf::loadScenarioText(ScenarioText, std::string(TCHAR_TO_UTF8(*Scenario)) + ".scn", *Sim, Extras, Err)) { Error = ToF(Err); Sim.Reset(); return false; }
	PlayerSide = Extras.playerSide;

	Battle = MakeUnique<sf::Battle>(*Sim, PlayerSide);
	TableView = MakeUnique<sf::TableView>(*Sim, PlayerSide);

	// Scenario "start" lines are console commands. The table understands "follow <ship> <leader> [spans]";
	// anything else is logged and skipped until the order menus arrive in Unreal.
	for (const std::string& Cmd : Extras.startCommands)
	{
		std::istringstream In(Cmd); std::string Verb, A, B; double Spans = 0.5;
		In >> Verb >> A >> B; In >> Spans;
		sf::Ship* S = Sim->shipByCallsign(A); sf::Ship* L = Sim->shipByCallsign(B);
		if (Verb == "follow" && S && L) Sim->orderFollow(S->id, L->id, Spans * sf::SPAN_KM);
		else UE_LOG(LogSilentFleet, Warning, TEXT("Skipped scenario start command: %s"), *ToF(Cmd));
	}
	UE_LOG(LogSilentFleet, Log, TEXT("Loaded %s: %d ships"), *ToF(Sim->scenarioName), int32(Sim->ships.size()));
	return true;
}

int32 FSFSimSession::Step()
{
	if (!Battle) return -1;
	const int32 Top = TableView->addEvents(Battle->tick());
	return Top;
}

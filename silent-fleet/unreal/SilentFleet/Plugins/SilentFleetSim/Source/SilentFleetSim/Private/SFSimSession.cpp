#include "SFSimSession.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "sf/ai.hpp"
#include "sf/battle.hpp"
#include "sf/scenario.hpp"
#include "sf/world.hpp"
#include "console.hpp"
#include "table.hpp"

#include <cstdlib>
#include <sstream>
#include <string>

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
	Console.Reset(); TableView.Reset(); Sim.Reset(); Db.Reset();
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

	Console = MakeUnique<sf::Console>(*Sim, PlayerSide);
	Console->rank = sf::Rank(Extras.rank);
	for (const auto& [Side, Level] : Extras.aiLevel)
		if (Side >= 0 && Side < int(Console->battle.ais.size())) Console->battle.ais[size_t(Side)]->setLevel(Level);
	TableView = MakeUnique<sf::TableView>(*Sim, PlayerSide);
	for (const std::string& Cmd : Extras.startCommands) Console->exec(Cmd); // scenario "start" lines, e.g. "follow aa1 bb1 0.3"
	UE_LOG(LogSilentFleet, Log, TEXT("Loaded %s: %d ships"), *ToF(Sim->scenarioName), int32(Sim->ships.size()));
	return true;
}

sf::Battle* FSFSimSession::GetBattle() const { return Console ? &Console->battle : nullptr; }

int32 FSFSimSession::Step()
{
	if (!Console) return -1;
	return TableView->addEvents(Console->battle.tick());
}

FString FSFSimSession::Exec(const FString& Command)
{
	if (!Console) return FString();
	const std::string Out = Console->exec(std::string(TCHAR_TO_UTF8(*Command)));
	// one plot-log line per answer line, most important first
	std::istringstream In(Out); std::string Line;
	TArray<std::string> Lines;
	while (std::getline(In, Line)) if (!Line.empty() && Line[0] != '>') Lines.Add(TableView->speaker(Line)); // "bb1: aye." -> "BB-1 Resolute: aye."
	for (int32 i = Lines.Num() - 1; i >= 0; --i) TableView->addNote(Sim->time(), 2, Lines[i]);
	std::string Shown;
	for (const std::string& L : Lines) Shown += L + "\n";
	return ToF(Shown.empty() ? Out : Shown);
}

// One running battle: class data, world, AI crews and the table picture for the player's side.
// Plain C++ (no UObject), so the battle manager actor and the automation tests share it.
#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

namespace sf { class ClassDB; class World; class Battle; class TableView; struct Event; }

class SILENTFLEETSIM_API FSFSimSession
{
public:
	FSFSimSession();
	~FSFSimSession();

	// Folder that holds classes.cfg, tuning.cfg and scenarios/ (the plugin's Data folder).
	static FString DataDir();

	// Loads data/<classes, tuning> and scenarios/<Scenario>.scn. Returns false and fills Error on failure.
	bool Load(const FString& Scenario, FString& Error);
	bool IsLoaded() const { return Battle.IsValid(); }

	// Advances one simulated second. Returns the highest priority of the player's new log lines (-1 if none).
	int32 Step();

	int32 PlayerSide = 0;
	sf::World* World() const { return Sim.Get(); }
	sf::Battle* GetBattle() const { return Battle.Get(); }
	sf::TableView* Table() const { return TableView.Get(); }

private:
	TUniquePtr<sf::ClassDB> Db;
	TUniquePtr<sf::World> Sim;
	TUniquePtr<sf::Battle> Battle;
	TUniquePtr<sf::TableView> TableView;
};

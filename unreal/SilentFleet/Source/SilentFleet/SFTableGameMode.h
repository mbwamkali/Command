// Sets up the table: spawns the battle manager (if the level has none), the camera pawn,
// the controller and the HUD. Works on an empty level, so the project needs no map asset yet.
//
// Command line (handy for testing on the workstation):
//   -SFScenario=first_contact   scenario under Plugins/SilentFleetSim/Data/scenarios
//   -SFRate=60                  start the clock at this rate
//   -SFShot=20                  after 20 s save Saved/Screenshots/.../SFTable.png and quit
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "SFTableGameMode.generated.h"

UCLASS()
class SILENTFLEET_API ASFTableGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ASFTableGameMode();
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	float ShotAfter = -1.f, Elapsed = 0.f;
	float SlowAt = -1.f, SlowRate = 10.f; // -SFSlowAt=<game s> -SFSlowRate=<x>: fast-forward, then play at this rate (screenshots)
	int32 ShotStage = 0;
};

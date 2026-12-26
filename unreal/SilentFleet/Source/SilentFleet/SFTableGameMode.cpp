#include "SFTableGameMode.h"

#include "EngineUtils.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SFBattleManager.h"
#include "SFTableController.h"
#include "SFTableHUD.h"
#include "SFTablePawn.h"
#include "SFShipModels.h"
#include "SFTableStage.h"
#include "UnrealClient.h"

ASFTableGameMode::ASFTableGameMode()
{
	DefaultPawnClass = ASFTablePawn::StaticClass();
	PlayerControllerClass = ASFTableController::StaticClass();
	HUDClass = ASFTableHUD::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
}

void ASFTableGameMode::StartPlay()
{
	TActorIterator<ASFBattleManager> It(GetWorld());
	ASFBattleManager* B = It ? *It : nullptr;
	if (!B)
	{
		FActorSpawnParameters P; P.Name = TEXT("BattleManager");
		B = GetWorld()->SpawnActor<ASFBattleManager>(ASFBattleManager::StaticClass(), FTransform::Identity, P);
		B->bDrawDebug = false; // the HUD draws the table
		FString Scenario;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFScenario="), Scenario)) B->Scenario = Scenario;
	}
	GetWorld()->SpawnActor<ASFShipModels>(ASFShipModels::StaticClass(), FTransform::Identity); // 3D ships up close
	GetWorld()->SpawnActor<ASFTableStage>(ASFTableStage::StaticClass(), FTransform::Identity); // the table you stand beside
	Super::StartPlay(); // BeginPlay on actors: the manager loads its scenario here
	float Rate = 0.f;
	if (FParse::Value(FCommandLine::Get(), TEXT("SFRate="), Rate)) B->SetTimeRate(Rate);
	if (FParse::Param(FCommandLine::Get(), TEXT("SFNoSlow"))) B->SlowDownTo = 600.f; // screenshots: don't drop to 10x on news
	FParse::Value(FCommandLine::Get(), TEXT("SFShot="), ShotAfter);
	FParse::Value(FCommandLine::Get(), TEXT("SFSlowAt="), SlowAt);
	FParse::Value(FCommandLine::Get(), TEXT("SFSlowRate="), SlowRate);
}

void ASFTableGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (SlowAt >= 0.f)
		for (TActorIterator<ASFBattleManager> It(GetWorld()); It; ++It)
		{
			TArray<FSFShot> S; TArray<FSFHit> Hi; TArray<FSFFlak> Fl; float T = 0.f;
			It->GetWeaponsFire(S, Hi, Fl, T);
			if (T >= SlowAt) { It->SetTimeRate(SlowRate); SlowAt = -1.f; }
		}
	if (ShotAfter < 0.f) return;
	Elapsed += DeltaSeconds;
	if (ShotStage == 0 && Elapsed >= ShotAfter)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("SFTable.png")), true, false);
		ShotStage = 1;
	}
	else if (ShotStage == 1 && Elapsed >= ShotAfter + 2.f)
	{
		ShotStage = 2;
		FPlatformMisc::RequestExit(false, TEXT("SFShot done"));
	}
}

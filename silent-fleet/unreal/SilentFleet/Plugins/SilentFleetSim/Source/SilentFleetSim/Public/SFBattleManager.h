// Drop one of these in a level: it loads a scenario, runs the sim with time compression,
// and hands the table picture to Blueprints/UMG. With bDrawDebug it also sketches the table
// with debug lines, enough to see the battle move before the real table view exists.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SFTableTypes.h"
#include "SFSimSession.h"   // complete type: the generated code destroys the TUniquePtr
#include "SFBattleManager.generated.h"


UCLASS()
class SILENTFLEETSIM_API ASFBattleManager : public AActor
{
	GENERATED_BODY()

public:
	ASFBattleManager();
	virtual ~ASFBattleManager() override;

	// scenario file name under Data/scenarios, without .scn
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Silent Fleet") FString Scenario = TEXT("first_contact");
	// simulated seconds per real second; 0 = paused
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Silent Fleet", meta = (ClampMin = "0", ClampMax = "600")) float TimeRate = 0.f;
	// rate the clock drops to when crews report something notable (new contact, under fire...)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Silent Fleet") float SlowDownTo = 10.f;
	// world units per km on the table (100 = 1 m per km)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Silent Fleet") float UnitsPerKm = 100.f;
	// escorts closer than this to their unit leader fold into its marker
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Silent Fleet") float FoldKm = 5.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Silent Fleet") bool bDrawDebug = true;

	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") bool StartBattle(FString& Error);
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") void SetTimeRate(float Rate);
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FString GetClockText() const;
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFTableMarker> GetMarkers() const;
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFLogLine> GetLog(int32 MaxLines = 50) const;
	// orders return "" when given, otherwise the crew's reason
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString OrderMove(int32 ShipId, FVector WorldLocation);
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString OrderSpeed(int32 ShipId, ESFSpeed Speed);

	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FVector KmToWorld(FVector2D Km) const;
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FVector2D WorldToKm(FVector World) const;

	FSFSimSession* Session() const { return Sim.Get(); }

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;

private:
	TUniquePtr<FSFSimSession> Sim;
	double Accum = 0.0;
	void DrawDebugTable() const;
};

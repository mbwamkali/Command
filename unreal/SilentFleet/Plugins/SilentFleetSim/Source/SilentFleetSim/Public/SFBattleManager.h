// Drop one of these in a level: it loads a scenario, runs the sim with time compression,
// and hands the table picture to Blueprints/UMG. With bDrawDebug it also sketches the table
// with debug lines, enough to see the battle move before the real table view exists.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SFTableTypes.h"
#include "SFSimSession.h"   // complete type: the generated code destroys the TUniquePtr
#include "SFRemoteSession.h"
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
	// "host:port" of a running sf-service: the battle runs there and this table only shows and orders it.
	// Empty = run the sim inside the game (as before). Command line: -SFService=127.0.0.1:7300
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Silent Fleet") FString ServiceAddress;
	// true while this table is connected to sf-service
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") bool IsRemote() const { return Remote.IsValid(); }

	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") bool StartBattle(FString& Error);
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") void SetTimeRate(float Rate);
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FString GetClockText() const;
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFTableMarker> GetMarkers() const;
	// newest first; Skip lines back from the newest (to scroll back through the battle)
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFLogLine> GetLog(int32 MaxLines = 50, int32 Skip = 0) const;
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") int32 GetLogCount() const;
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFWreck> GetWrecks() const;
	// weapons fire this side can see: shells in flight, and hits and AA fire from the last sim step. SimTime tells
	// which step they belong to (the same step is returned until the sim moves on).
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") void GetWeaponsFire(TArray<FSFShot>& Shots, TArray<FSFHit>& Hits, TArray<FSFFlak>& Flak, float& SimTime) const;
	// air defence mix: AA missiles in flight (Location = missile, Origin = launch point, Aim = target squadron) and
	// close-in mounts firing at torpedoes this step (Origin = ship, Location = torpedo). Both empty when the mix is off.
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") void GetAirDefence(TArray<FSFShot>& Missiles, TArray<FSFShot>& Ciws) const;
	// testing: enemy hull and shields shown exactly once identified, instead of sensor estimates
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") void SetExactEnemyStatus(bool bExact);
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") bool GetExactEnemyStatus() const;
	// orders return "" when given, otherwise the crew's reason
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString OrderMove(int32 ShipId, FVector WorldLocation);
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString OrderSpeed(int32 ShipId, ESFSpeed Speed);

	// The order menu for a ship, its task unit or its task group. Title says who gets the orders;
	// Spec is the name the order commands use for them.
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") TArray<FSFMenuItem> GetMenu(int32 ShipId, ESFScope Scope, FString& Title, FString& Spec) const;
	// Gives a menu order. TargetToken: a marker's Desig for ships and contacts, or PointToken() for a point.
	// Returns the crews' answer (also added to the plot log).
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString IssueOrder(const FString& Spec, const FSFMenuItem& Item, const FString& TargetToken);
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FString PointToken(FVector WorldLocation) const;
	// Any order command the text simulator accepts ("move bb1 3 2", "status"...). Returns the answer.
	UFUNCTION(BlueprintCallable, Category = "Silent Fleet") FString ExecCommand(const FString& Command);

	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FVector KmToWorld(FVector2D Km) const;
	UFUNCTION(BlueprintPure, Category = "Silent Fleet") FVector2D WorldToKm(FVector World) const;

	FSFSimSession* Session() const { return Sim.Get(); }
	FSFRemoteSession* RemoteSession() const { return Remote.Get(); }

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;

private:
	TUniquePtr<FSFSimSession> Sim;
	TUniquePtr<FSFRemoteSession> Remote;
	double Accum = 0.0;
	bool HasBattle() const;
	FString CallsignOf(int32 ShipId) const;   // own ship's callsign (orders name ships by it)
	void DrawDebugTable() const;
};

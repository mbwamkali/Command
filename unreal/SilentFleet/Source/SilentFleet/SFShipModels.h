// 3D ships on the zoomed-in table. Once a ship is long enough on screen (SFShips::ModelStartPx) a model built from its
// class recipe (or an imported mesh at /Game/Ships/<TYPE>) sits under the HUD silhouette, which fades out over it.
// Also: a backdrop plane in the table colour (the HUD stops painting its opaque background while this runs), the
// light, fixed exposure, and the sinking roll of fresh wrecks. Turn off with -SFNoModels.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SFShipRecipes.h"
#include "SFTableTypes.h"
#include "SFShipModels.generated.h"

class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class ASFTableController;

UCLASS()
class SILENTFLEET_API ASFShipModels : public AActor
{
	GENERATED_BODY()
public:
	ASFShipModels();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	// true once the world draws the table (backdrop and models); the HUD then leaves its background out
	bool IsDrawingTable() const { return bReady; }
	int32 ShownModels() const { return Shown; }
	// the table colour the backdrop aims for (the HUD's own)
	static FLinearColor TableColor();
	// coast shells leave from the station's centre in the sim: start them at the battery muzzle (Coast_ empty) nearest their aim
	void MoveCoastShots(TArray<FSFShot>& Shots) const;

private:
	struct FTurret
	{
		UStaticMeshComponent* C = nullptr;
		FQuat Mount = FQuat::Identity;    // the mount's rest frame in the ship (X along the guns, Z its up)
		float Min = -180.f, Max = 180.f;  // turn range, models' sign (positive to port)
		float Angle = 0.f;
		bool bCoast = false;              // a station's coast battery: aims only where coast shells go
		FVector Muzzle = FVector::ZeroVector; bool bHasMuzzle = false; // its Coast_ muzzle in the turret part's own space, so it turns with it
	};
	// a ship model in parts: hull and turret meshes, with the mounts from <TYPE>.mounts.json
	struct FTurretSet
	{
		UStaticMesh* Hull = nullptr;
		double LengthCm = 1.0;
		double EngineZCm = 0.0; bool bHasEngines = false; // mean height of the Engine_ empties (the drive line)
		TArray<FVector> CoastCm; // Coast_ empties: the coast batteries' muzzles
		FVector HubCm = FVector::ZeroVector; bool bHasHub = false; // Hub_01 empty: a station turns about it, and it sits on the marker
		struct FMount { UStaticMesh* Mesh = nullptr; FVector PosCm = FVector::ZeroVector; FQuat Rot = FQuat::Identity; float Min = -180.f, Max = 180.f; bool bCoast = false; };
		TArray<FMount> Mounts;
	};
	struct FModel
	{
		FString Type;
		bool bOwn = true;
		bool bImported = false;
		USceneComponent* Root = nullptr;
		TArray<UStaticMeshComponent*> Parts;
		TArray<ESFPartRole> Roles;
		bool bUsed = false;
		bool bWreck = false;
		TArray<FTurret> Turrets;
		double LiftZ = 0.0; // root units (ship length = 100): raises an imported model so its middle, not its deck, is at table height
		FVector AimAt = FVector::ZeroVector; double AimUntil = -1.0; // where its guns last fired (world), and until when to hold it
		FVector CoastAt = FVector::ZeroVector; double CoastUntil = -1.0; // the same for its coast batteries
		TArray<FVector> CoastWorld; // where the coast muzzles are now (they turn with their turrets)
		FVector MarkerAt = FVector::ZeroVector;
		FVector2D Pivot = FVector2D::ZeroVector; // root units: the point (Hub_01) that sits on the marker and that it turns about
	};
	const FTurretSet* TurretSetFor(const FString& Type);
	void AimTurrets(FModel& M, const FVector* Target, const FVector* CoastTarget, float RealDt);
	FModel Acquire(const FString& Type, bool bOwn, bool bWreck);
	void Paint(FModel& M, bool bOwn, bool bWreck);
	void Release(int32 Key);
	UMaterialInstanceDynamic* Mat(ESFPartRole Role, int32 Look); // Look: 0 own, 1 enemy, 2 wreck
	UStaticMesh* MeshFor(ESFPartShape S) const;

	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Cube;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Cylinder;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Cone;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Sphere;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Backdrop;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Mats; // role x look
	UPROPERTY(Transient) TArray<TObjectPtr<UObject>> Keep;                  // components and imported meshes, kept from GC

	TMap<int32, FModel> Live;            // marker id (wrecks: -1 - id) -> model in use
	TArray<FModel> Free;                 // pooled models, hidden
	TMap<FString, UStaticMesh*> Imported; // type -> imported mesh or null (looked up once)
	TMap<FString, TSharedPtr<FTurretSet>> TurretSets; // type -> hull + turrets, or null (looked up once)
	double LastRealTime = -1.0;
	bool bReady = false;
	bool bOff = false;
	int32 Shown = 0;
};

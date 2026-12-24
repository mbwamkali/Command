// 3D ships on the zoomed-in table. Once a ship is long enough on screen (SFShips::ModelStartPx) a model built from its
// class recipe (or an imported mesh at /Game/Ships/<TYPE>) sits under the HUD silhouette, which fades out over it.
// Also: a backdrop plane in the table colour (the HUD stops painting its opaque background while this runs), the
// light, fixed exposure, and the sinking roll of fresh wrecks. Turn off with -SFNoModels.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SFShipRecipes.h"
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

private:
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
	};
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
	bool bReady = false;
	bool bOff = false;
	int32 Shown = 0;
};

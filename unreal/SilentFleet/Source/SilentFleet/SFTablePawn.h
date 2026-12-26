// A camera hanging over the table, looking straight down with an orthographic lens.
// The table itself is drawn by ASFTableHUD; the camera is here so 3D models can sit on the table later.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "SFTablePawn.generated.h"

class UCameraComponent;
struct FSFTableStand;

UCLASS()
class SILENTFLEET_API ASFTablePawn : public APawn
{
	GENERATED_BODY()

public:
	ASFTablePawn();

	UPROPERTY(VisibleAnywhere, Category = "Silent Fleet") TObjectPtr<UCameraComponent> Camera;

	// TiltDeg: how far the camera leans back from looking straight down (it looks north, so ship sides show)
	void SetView(const FVector2D& Center, double OrthoWidth, double TiltDeg = 0.0);
	// the table view: a normal lens at the eye of someone standing beside the table
	void SetStand(const FSFTableStand& Stand);
};

// Mouse and keyboard on the table.
//   Left click: select a ship or contact.   Left drag: pan.   Wheel: zoom at the cursor.
//   Right click: selected ship sets course there.
//   Space: pause / run.  1-6: pause, 1x, 10x, 60x, 300x, 600x.  Q / C / F: quiet, cruise, flank.
//   R: all radar rings.  G: all gun rings.  N: names.  Home: fit everything.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SFTableMap.h"
#include "SFTableController.generated.h"

class ASFBattleManager;
class ASFTableHUD;

UCLASS()
class SILENTFLEET_API ASFTableController : public APlayerController
{
	GENERATED_BODY()

public:
	ASFTableController();
	virtual void PlayerTick(float DeltaTime) override;
	virtual void BeginPlay() override;

	FSFTableMap Map;
	int32 SelectedId = -1;
	bool bAllRadar = false, bAllGuns = false, bNames = true;
	FString Toast; float ToastLeft = 0.f; // short message under the top bar (order refused...)

	ASFBattleManager* Battle() const;
	void FitAll();
	void SetRate(float Rate);

private:
	FVector2D Center = FVector2D::ZeroVector;
	double UnitsPerPixel = 600.0;
	bool bPressed = false, bDragging = false, bFitted = false;
	FVector2D PressPos, LastPos;
	void UpdateMap();
	void ZoomAt(const FVector2D& Screen, double Factor);
	int32 Pick(const FVector2D& Screen) const;
	void Say(const FString& Text) { Toast = Text; ToastLeft = 4.f; }
	ASFTableHUD* TableHUD() const;
};

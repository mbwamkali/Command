// The table you stand beside: a glass screen in a heavy frame on a pedestal, in a dark room. The HUD draws the map into
// Glass each frame and the glass plane shows it. Shown only in the table view (V); the straight-down plot hides it.
// Plain on purpose: built from the engine's basic shapes, to be replaced by the real table and room models.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SFTableStage.generated.h"

class UTextureRenderTarget2D;

UCLASS()
class SILENTFLEET_API ASFTableStage : public AActor
{
	GENERATED_BODY()
public:
	ASFTableStage();
	virtual void BeginPlay() override;
	void SetShown(bool bShow);
	// the picture on the glass; null when the stage could not be built (the controller then stays in the plot view)
	UTextureRenderTarget2D* GlassTarget() const { return Glass; }

private:
	UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> Glass;
	UPROPERTY(Transient) TArray<TObjectPtr<UObject>> Keep; // components and materials, kept from GC
	bool bShown = true;
};

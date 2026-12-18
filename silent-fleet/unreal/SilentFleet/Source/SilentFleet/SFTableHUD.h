// Draws the commander's planning table on the canvas: grid in spans, ship silhouettes that stay
// the same size at any zoom, labels by type code and hull number, contacts that firm up from "?"
// to identified types, range rings, courses, the clock, rate buttons, selected ship and plot log.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SFTableHUD.generated.h"

struct FSFTableMarker;

UCLASS()
class SILENTFLEET_API ASFTableHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	// true if a top-bar button is under the point; Rate = the time rate it sets, or -1 for "Fit"
	bool HitButton(const FVector2D& P, float& Rate) const;

private:
	struct FButton { FBox2D Box; float Rate; };
	TArray<FButton> Buttons;
	TArray<FBox2D> Placed; // label boxes drawn this frame, to keep labels from landing on each other

	void Line(double X0, double Y0, double X1, double Y1, const FLinearColor& Col, float Thick = 1.f);
	void Ring(const FVector2D& C, double R, const FLinearColor& Col, bool bDashed, const FString& Label);
	void Fill(const TArray<FVector2D>& Poly, const FVector2D& About, const FLinearColor& Col);
	void Outline(const TArray<FVector2D>& Poly, const FLinearColor& Col, float Thick = 1.5f);
	void Ship(const FSFTableMarker& M, const FVector2D& P, const FLinearColor& Col, float Alpha);
	void Label(const FVector2D& P, float Offset, const FString& Top, const FString& Sub, const FLinearColor& Col, float Alpha);
	void Panel(float X, float Y, float W, float H);
};

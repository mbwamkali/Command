// Draws the commander's planning table on the canvas: grid in spans, ship silhouettes that stay
// the same size at any zoom, labels by type code and hull number, contacts that firm up from "?"
// to identified types, range rings, courses, the clock, rate buttons, selected ship and plot log.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SFTableEffects.h"
#include "SFTableTypes.h"
#include "SFTableHUD.generated.h"


UCLASS()
class SILENTFLEET_API ASFTableHUD : public AHUD
{
	GENERATED_BODY()

public:
	ASFTableHUD();
	virtual void DrawHUD() override;
	virtual void Tick(float DeltaSeconds) override; // table view: draws the map's picture onto the glass
	enum class EButton : uint8 { Rate, Fit, Scope, Category, Item, Cancel, Collapse, GameMenu, MenuAction, LogLatest };
	struct FButton { FBox2D Box; EButton Kind = EButton::Rate; int32 Index = 0; float Rate = 0.f; };
	// the button under the point, if any
	const FButton* HitButton(const FVector2D& P) const;

	// order menu shown this frame (the controller acts on clicks into it)
	TArray<FSFMenuItem> MenuItems;
	TArray<FString> MenuCategories;
	FString MenuSpec, MenuTitle;
	// where the plot log is on screen (the wheel scrolls it there instead of zooming)
	FBox2D LogBox = FBox2D(ForceInit);

private:
	TArray<FButton> Buttons;
	void Button(float X, float Y, float W, float H, const FString& Text, bool bOn, EButton Kind, int32 Index, float Rate = 0.f, UFont* Font = nullptr, bool bLeft = false);
	float DrawMenu(float X, float Y, float W);
	void DrawGameMenu(float W, float H);
	TArray<FBox2D> Placed; // label boxes drawn this frame, to keep labels from landing on each other

	// the map itself. The plot view draws it in one go; the table view draws the marks onto the glass (Tick) and the
	// words over the room (DrawHUD), so they face you at one readable size. Positions are always in the map's picture.
	void DrawPlot(class ASFTableController* PC, class ASFBattleManager* B, const TArray<FSFTableMarker>& Markers);
	bool bMarks = true, bWords = true;    // what this pass draws
	float LineK = 1.f, MarkK = 1.f;       // picture pixels per monitor pixel, for lines and for ship symbols
	bool Eye(const FVector2D& P, FVector2D& Out) const; // picture -> monitor; false when off the glass or out of sight
	void Words(const FString& T, const FLinearColor& Col, const FVector2D& P, const FVector2D& Off, UFont* Font);
	void Line(double X0, double Y0, double X1, double Y1, const FLinearColor& Col, float Thick = 1.f);
	void Ring(const FVector2D& C, double R, const FLinearColor& Col, bool bDashed, const FString& Label);
	void Fill(const TArray<FVector2D>& Poly, const FVector2D& About, const FLinearColor& Col);
	void Outline(const TArray<FVector2D>& Poly, const FLinearColor& Col, float Thick = 1.5f);
	void Ship(const FSFTableMarker& M, const FVector2D& P, const FLinearColor& Col, float Alpha);
	float ShipLenPx(const FSFTableMarker& M) const; // fixed size far out, true length once that is bigger
	void Torpedo(const FSFTableMarker& M, const FVector2D& P, const FLinearColor& Col, float Alpha);
	void StatusBars(float X, float Y, float BW, const FSFTableMarker& M, float Alpha); // enemy hull and shields, inside its label
	void DrawHelp(float W, float H);
	FVector2D MouseAt = FVector2D(-1e4, -1e4); // this frame's cursor, for hover labels
	double PxPerKm = 1.0; // this frame's zoom
	// returns false when there was no free spot and the label was left out (bMust: draw it anyway)
		bool Label(const FVector2D& P, float Offset, const FString& Top, const FString& Sub, const FLinearColor& Col, float Alpha, bool bMust = false, const FSFTableMarker* Bars = nullptr);
	void Panel(float X, float Y, float W, float H);
	// zoom-in ships: the 3D models under the silhouettes, and the effects drawn over them
	TWeakObjectPtr<class ASFShipModels> Models;
	bool bWorldTable = false;
	float TiltY = 1.f;          // this frame's north-south squeeze from the tilt   // the world draws the table background this frame (models on)
	float ModelBlendFor(const FSFTableMarker& M) const; // 0 = silhouette only, 1 = model only
	FSFTableEffects Effects;
};

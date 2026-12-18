#include "SFTableController.h"

#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "SFBattleManager.h"
#include "SFTableHUD.h"
#include "SFTablePawn.h"

ASFTableController::ASFTableController()
{
	bShowMouseCursor = true;
	DefaultMouseCursor = EMouseCursor::Crosshairs;
}

void ASFTableController::BeginPlay()
{
	Super::BeginPlay();
	FInputModeGameAndUI Mode;
	Mode.SetHideCursorDuringCapture(false);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(Mode);
}

ASFBattleManager* ASFTableController::Battle() const
{
	TActorIterator<ASFBattleManager> It(GetWorld());
	return It ? *It : nullptr;
}

ASFTableHUD* ASFTableController::TableHUD() const { return Cast<ASFTableHUD>(GetHUD()); }

void ASFTableController::SetRate(float Rate)
{
	if (ASFBattleManager* B = Battle()) B->SetTimeRate(Rate);
}

void ASFTableController::UpdateMap()
{
	int32 W = 0, H = 0; GetViewportSize(W, H);
	Map.W = FMath::Max(W, 1); Map.H = FMath::Max(H, 1);
	Map.Center = Center; Map.UnitsPerPixel = UnitsPerPixel;
	if (ASFTablePawn* P = Cast<ASFTablePawn>(GetPawn())) P->SetView(Center, UnitsPerPixel * Map.W);
}

void ASFTableController::FitAll()
{
	ASFBattleManager* B = Battle(); if (!B) return;
	FBox2D Box(ForceInit);
	for (const FSFTableMarker& M : B->GetMarkers()) Box += FVector2D(M.Location.X, M.Location.Y);
	if (!Box.bIsValid) return;
	Box = Box.ExpandBy(20.0 * B->UnitsPerKm); // 2 spans of margin
	FVector2D Size = Box.GetSize();
	// never closer than about 40 spans across: ranges here are long, and the first contacts sit 10-25 spans out
	Size.Y = FMath::Max(Size.Y, 400.0 * B->UnitsPerKm);
	Center = Box.GetCenter();
	UnitsPerPixel = FMath::Max(Size.Y / FMath::Max(Map.W - 360.0, 200.0), Size.X / FMath::Max(Map.H - 120.0, 200.0));
	UpdateMap();
}

void ASFTableController::ZoomAt(const FVector2D& Screen, double Factor)
{
	const FVector Before = Map.ToWorld(Screen);
	UnitsPerPixel = FMath::Clamp(UnitsPerPixel * Factor, 5.0, 20000.0);
	UpdateMap();
	const FVector After = Map.ToWorld(Screen);
	Center += FVector2D(Before.X - After.X, Before.Y - After.Y);
	UpdateMap();
}

int32 ASFTableController::Pick(const FVector2D& Screen) const
{
	ASFBattleManager* B = Battle(); if (!B) return -1;
	int32 Best = -1; double BestD = 22.0;
	for (const FSFTableMarker& M : B->GetMarkers())
	{
		if (M.FoldedInto >= 0 || M.Kind == ESFObjKind::Torpedo) continue;
		const double D = FVector2D::Distance(Map.ToScreen(M.Location), Screen);
		if (D < BestD) { BestD = D; Best = M.Id; }
	}
	return Best;
}

void ASFTableController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	UpdateMap();
	ASFBattleManager* B = Battle();
	if (!B) return;
	if (!bFitted && B->GetMarkers().Num()) { FitAll(); bFitted = true; }
	if (ToastLeft > 0.f) ToastLeft -= DeltaTime;
	B->FoldKm = 40.0 * UnitsPerPixel / B->UnitsPerKm; // escorts within ~40 px of their leader fold into it

	float MX = 0, MY = 0;
	const bool bHaveMouse = GetMousePosition(MX, MY);
	const FVector2D Mouse(MX, MY);

	// keyboard
	static const float Rates[] = {0.f, 1.f, 10.f, 60.f, 300.f, 600.f};
	static const FKey RateKeys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six};
	for (int32 i = 0; i < 6; ++i) if (WasInputKeyJustPressed(RateKeys[i])) SetRate(Rates[i]);
	if (WasInputKeyJustPressed(EKeys::SpaceBar)) SetRate(B->TimeRate > 0.f ? 0.f : 1.f);
	if (WasInputKeyJustPressed(EKeys::R)) bAllRadar = !bAllRadar;
	if (WasInputKeyJustPressed(EKeys::G)) bAllGuns = !bAllGuns;
	if (WasInputKeyJustPressed(EKeys::N)) bNames = !bNames;
	if (WasInputKeyJustPressed(EKeys::Home)) FitAll();
	const TPair<FKey, ESFSpeed> SpeedKeys[] = {{EKeys::Q, ESFSpeed::Quiet}, {EKeys::C, ESFSpeed::Cruise}, {EKeys::F, ESFSpeed::Flank}};
	for (const auto& SK : SpeedKeys)
		if (WasInputKeyJustPressed(SK.Key) && SelectedId >= 0)
		{
			const FString Why = B->OrderSpeed(SelectedId, SK.Value);
			if (!Why.IsEmpty()) Say(Why);
		}

	if (!bHaveMouse) return;

	// wheel zoom at the cursor
	if (WasInputKeyJustPressed(EKeys::MouseScrollUp)) ZoomAt(Mouse, 1.0 / 1.25);
	if (WasInputKeyJustPressed(EKeys::MouseScrollDown)) ZoomAt(Mouse, 1.25);

	// left button: click selects (or presses a HUD button), drag pans
	if (WasInputKeyJustPressed(EKeys::LeftMouseButton)) { bPressed = true; bDragging = false; PressPos = LastPos = Mouse; }
	if (bPressed && IsInputKeyDown(EKeys::LeftMouseButton))
	{
		if (FVector2D::Distance(Mouse, PressPos) > 5.0) bDragging = true;
		if (bDragging)
		{
			const FVector2D D = Mouse - LastPos;
			Center += FVector2D(D.Y * UnitsPerPixel, -D.X * UnitsPerPixel);
			UpdateMap();
		}
		LastPos = Mouse;
	}
	if (bPressed && WasInputKeyJustReleased(EKeys::LeftMouseButton))
	{
		bPressed = false;
		if (!bDragging)
		{
			float Rate = -1.f;
			if (ASFTableHUD* Hud = TableHUD(); Hud && Hud->HitButton(Mouse, Rate)) { if (Rate >= 0.f) SetRate(Rate); else FitAll(); }
			else SelectedId = Pick(Mouse);
		}
	}

	// right click: course for the selected own ship
	if (WasInputKeyJustPressed(EKeys::RightMouseButton) && SelectedId >= 0)
	{
		bool bOwn = false;
		for (const FSFTableMarker& M : B->GetMarkers()) if (M.Id == SelectedId) { bOwn = M.bOwn && M.Kind == ESFObjKind::Ship; break; }
		if (bOwn)
		{
			const FString Why = B->OrderMove(SelectedId, Map.ToWorld(Mouse));
			if (!Why.IsEmpty()) Say(Why);
		}
	}
}

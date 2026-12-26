#include "SFTableController.h"

#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SFBattleManager.h"
#include "SFTableHUD.h"
#include "SFTablePawn.h"
#include "SFTableStage.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"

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

void ASFTableController::TickTour(float DeltaTime)
{
	ASFBattleManager* B = Battle(); if (!B) return;
	if (TourAt >= Tour.Num()) { if ((TourClock += DeltaTime) > 2.f) Quit(); return; }
	if (TourClock == 0.f)
	{
		// frame the next ship: its hull fills TourFill of the screen width
		FollowId = -1; FocusWanted = Tour[TourAt]; bTourShot = false;
		for (const FSFTableMarker& M : B->GetMarkers()) if (M.Desig == FocusWanted && M.LengthKm > 0.f)
		{
			FVector2D Vp(1920, 1080); if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Vp);
			UnitsPerPixel = FMath::Clamp(double(M.LengthKm) * B->UnitsPerKm / (TourFill * FMath::Max(1.0, double(Vp.X))), 0.125, 20000.0); UpdateMap();
		}
	}
	TourClock += DeltaTime;
	if (!bTourShot && TourClock > 2.5f)   // give the models and effects a couple of seconds to settle
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("SFTour-") + Tour[TourAt] + TEXT(".png"))), false, false);
		bTourShot = true;
	}
	if (TourClock > 3.5f) { ++TourAt; TourClock = 0.f; }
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
	if (bTableView)
	{
		Stand.W = FMath::Max(W, 1); Stand.H = FMath::Max(H, 1);
		Stand.Place(Around, Lean, GlanceYaw, GlancePitch);
		Map.W = FSFTableStand::GlassPxW; Map.H = FSFTableStand::GlassPxH;
		Map.Center = Center; Map.UnitsPerPixel = UnitsPerPixel; Map.Tilt = 1.0;
		if (ASFTablePawn* P = Cast<ASFTablePawn>(GetPawn())) P->SetStand(Stand);
		return;
	}
	Map.W = FMath::Max(W, 1); Map.H = FMath::Max(H, 1);
	Map.Center = Center; Map.UnitsPerPixel = UnitsPerPixel; Map.Tilt = FMath::Cos(FMath::DegreesToRadians(TiltDeg));
	if (ASFTablePawn* P = Cast<ASFTablePawn>(GetPawn())) P->SetView(Center, UnitsPerPixel * Map.W, TiltDeg);
}

void ASFTableController::SetTableView(bool bTable)
{
	TActorIterator<ASFTableStage> It(GetWorld());
	if (bTable && (!It || !It->GlassTarget())) { bTable = false; Say(TEXT("The table could not be built, so this stays the straight-down plot.")); }
	const double Was = Map.W;
	bTableView = bTable; bBoxing = bPanning = bGlancing = bPressed = false; GlanceYaw = GlancePitch = 0.0;
	if (It) It->SetShown(bTable);
	UpdateMap();
	UnitsPerPixel *= Was / Map.W; // the same stretch of space across the picture
	UpdateMap();
}

void ASFTableController::MoveStand(float DeltaTime)
{
	ASFBattleManager* B = Battle(); if (!B) return;
	// lean in as the map is zoomed: upright from 250 km across the glass, fully over it at 8 km
	const double Km = UnitsPerPixel * Map.W / B->UnitsPerKm;
	const double Want = FMath::Clamp(FMath::Loge(250.0 / FMath::Max(Km, 0.1)) / FMath::Loge(250.0 / 8.0), 0.0, 1.0);
	Lean = FMath::FInterpTo(Lean, Want * Want * (3.0 - 2.0 * Want), double(DeltaTime), 4.0);
	const bool bCtrlDown = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
	if (!bGameMenu && !bCtrlDown)
	{
		if (IsInputKeyDown(EKeys::Z)) Around += 70.0 * DeltaTime; // to your left
		if (IsInputKeyDown(EKeys::X)) Around -= 70.0 * DeltaTime;
		Around = FMath::Fmod(Around, 360.0);
	}
	if (!bGlancing) { GlanceYaw = FMath::FInterpTo(GlanceYaw, 0.0, double(DeltaTime), 8.0); GlancePitch = FMath::FInterpTo(GlancePitch, 0.0, double(DeltaTime), 8.0); }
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
	const double PadX = bTableView ? 240.0 : 360.0, PadY = bTableView ? 240.0 : 120.0; // the plot leaves room for its panels
	UnitsPerPixel = FMath::Max(Size.Y / FMath::Max(Map.W - PadX, 200.0), Size.X / FMath::Max(Map.H - PadY, 200.0));
	UpdateMap();
}

void ASFTableController::ZoomAt(const FVector2D& Screen, double Factor)
{
	const FVector Before = Map.ToWorld(Screen);
	UnitsPerPixel = FMath::Clamp(UnitsPerPixel * Factor, bTableView ? 200.0 / Map.W : 0.125, 20000.0); // 0.125 uu/px: a battleship about 560 px long, for the 3D ships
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
		FVector2D At;
		const FVector2D On = Map.ToScreen(M.Location);
		if ((bTableView && !FSFTableStand::OnGlass(On)) || !PictureToScreen(On, At)) continue;
		const double D = FVector2D::Distance(At, Screen);
		if (D < BestD) { BestD = D; Best = M.Id; }
	}
	return Best;
}

void ASFTableController::Issue(const FSFMenuItem& Item, const FString& Spec, const FString& Target)
{
	if (ASFBattleManager* B = Battle()) Say(B->IssueOrder(Spec, Item, Target));
}

FString ASFTableController::SelectionSpec(const FString& MenuSpec) const
{
	ASFBattleManager* B = Battle();
	if (!B || Scope != ESFScope::Ship || SelectedIds.Num() < 2) return MenuSpec;
	TArray<FString> Names;
	for (const FSFTableMarker& M : B->GetMarkers())
		if (M.bOwn && M.Kind == ESFObjKind::Ship && SelectedIds.Contains(M.Id)) Names.Add(M.Desig);
	return Names.Num() ? FString::Join(Names, TEXT(",")) : MenuSpec;
}

void ASFTableController::ClickTable(const FVector2D& Mouse)
{
	ASFBattleManager* B = Battle(); if (!B) return;
	if (!bPending)
	{
		const int32 Was = SelectedId, Hit = Pick(Mouse);
		const bool bShift = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
		bool bHitOwnShip = false;
		for (const FSFTableMarker& M : B->GetMarkers()) if (M.Id == Hit) bHitOwnShip = M.bOwn && M.Kind == ESFObjKind::Ship;
		if (bShift && bHitOwnShip)
		{
			if (SelectedIds.Num() == 0 && SelectedId >= 0) SelectedIds.Add(SelectedId);
			if (SelectedIds.Contains(Hit)) SelectedIds.Remove(Hit); else SelectedIds.Add(Hit);
			SelectedId = SelectedIds.Num() ? SelectedIds[0] : -1;
		}
		else { SelectedId = Hit; SelectedIds.Reset(); if (bHitOwnShip) SelectedIds.Add(Hit); }
		if (SelectedId != Was) OpenCategory.Reset();
		return;
	}
	if (PendingItem.Target == ESFTargetKind::Point)
	{
		FVector2D On;
		if (!ScreenToPicture(Mouse, On)) { Say(TEXT("That's off the glass. Click a point on the map, or Esc to cancel.")); return; }
		bPending = false; Issue(PendingItem, PendingSpec, B->PointToken(Map.ToWorld(On)));
		return;
	}
	const int32 Id = Pick(Mouse);
	for (const FSFTableMarker& M : B->GetMarkers())
	{
		if (M.Id != Id || M.Kind != ESFObjKind::Ship) continue;
		const bool bWantOwn = PendingItem.Target != ESFTargetKind::Contact;
		if (M.bOwn != bWantOwn) { Say(bWantOwn ? TEXT("That's not one of ours. Click one of your ships.") : TEXT("That's one of ours. Click a contact.")); return; }
		bPending = false;
		Issue(PendingItem, PendingSpec, M.Desig);
		return;
	}
	Say(PendingItem.Target == ESFTargetKind::Contact ? TEXT("No contact there. Click a contact, or Esc to cancel.") : TEXT("No ship there. Click one of your ships, or Esc to cancel."));
}

void ASFTableController::OpenGameMenu()
{
	if (bGameMenu) return;
	bGameMenu = true; bConfirmExit = false; MenuNote.Reset(); bPending = false;
	if (ASFBattleManager* B = Battle()) { RateBeforeMenu = B->TimeRate; B->SetTimeRate(0.f); }
}

void ASFTableController::CloseGameMenu()
{
	if (!bGameMenu) return;
	bGameMenu = false; bConfirmExit = false; MenuNote.Reset();
	SetRate(RateBeforeMenu);
}

void ASFTableController::Quit()
{
	FPlatformMisc::RequestExit(false, TEXT("Silent Fleet: exit from the table"));
}

void ASFTableController::MenuAction(EMenu Action)
{
	switch (Action)
	{
	case EMenu::Resume: CloseGameMenu(); break;
	case EMenu::Restart:
		if (ASFBattleManager* B = Battle())
		{
			FString Error;
			if (B->StartBattle(Error)) { SelectedId = -1; SelectedIds.Reset(); LogSkip = 0; OpenCategory.Reset(); bFitted = false; CloseGameMenu(); Say(TEXT("Battle restarted.")); }
			else MenuNote = TEXT("Could not restart: ") + Error;
		}
		break;
	case EMenu::Save: MenuNote = TEXT("Saving battles is coming later."); break;
	case EMenu::Load: MenuNote = TEXT("Loading battles is coming later."); break;
	case EMenu::Settings: MenuNote = TEXT("Settings are coming later."); break;
	case EMenu::Screenshot: CloseGameMenu(); SetRate(0.f); ShotInFrames = 3; break; // stays paused for the picture; resume with Space
	case EMenu::Exit: bConfirmExit = true; break;
	case EMenu::ExitYes: Quit(); break;
	case EMenu::ExitNo: bConfirmExit = false; break;
	}
}

void ASFTableController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (bTableView) MoveStand(DeltaTime);
	UpdateMap();
	ASFBattleManager* B = Battle();
	if (!B) return;
	if (!bFitted && B->GetMarkers().Num())
	{
		// the close-up test hooks and -SFPlot use the straight-down plot; otherwise you start beside the table
		static bool bFirst = true;
		if (bFirst)
		{
			bFirst = false;
			const TCHAR* Cmd = FCommandLine::Get(); double Num = 0.0; FString Str;
			SetTableView(!(FParse::Param(Cmd, TEXT("SFPlot")) || FParse::Value(Cmd, TEXT("SFTour="), Str, false) || FParse::Value(Cmd, TEXT("SFZoom="), Num) || FParse::Value(Cmd, TEXT("SFTilt="), Num)));
			FParse::Value(Cmd, TEXT("SFAround="), Around);
		}
		FitAll(); bFitted = true;
		// -SFSpan=20: that many km across the picture, in either view
		double Span = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFSpan="), Span) && Span > 0.0) { UnitsPerPixel = Span * B->UnitsPerKm / Map.W; UpdateMap(); }
		// test hooks: -SFSelect=bb1 -SFOpen=Attack -SFOrder="move bb1 5 2"
		FString Arg;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFSelect="), Arg))
			for (const FSFTableMarker& M : B->GetMarkers()) if (M.bOwn && M.Desig == Arg) SelectedId = M.Id;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFOpen="), Arg)) OpenCategory = Arg;
		if (FParse::Param(FCommandLine::Get(), TEXT("SFFold"))) bPanelOpen = false;
		if (FParse::Param(FCommandLine::Get(), TEXT("SFMenu"))) OpenGameMenu();
		if (FParse::Param(FCommandLine::Get(), TEXT("SFHelp"))) bHelp = true;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFOrder="), Arg, false)) Say(B->ExecCommand(Arg));
		// close-up hooks: -SFZoom=0.25 (uu per pixel) -SFFocus=bb1 (follow that ship)
		double Tilt0 = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFTilt="), Tilt0)) { TiltTarget = TiltDeg = FMath::Clamp(Tilt0, 0.0, 60.0); UpdateMap(); }
		double Zoom = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFZoom="), Zoom) && Zoom > 0.0) { UnitsPerPixel = FMath::Clamp(Zoom, 0.125, 20000.0); UpdateMap(); }
		if (FParse::Value(FCommandLine::Get(), TEXT("SFFocus="), Arg)) FocusWanted = Arg;
		if (FParse::Value(FCommandLine::Get(), TEXT("SFTour="), Arg, false))
		{
			if (Arg == TEXT("all")) { for (const FSFTableMarker& M : B->GetMarkers()) if (M.bOwn && M.Kind == ESFObjKind::Ship) Tour.Add(M.Desig); }
			else Arg.ParseIntoArray(Tour, TEXT(","), true);
			FParse::Value(FCommandLine::Get(), TEXT("SFTourFill="), TourFill);
			bPanelOpen = false;
			if (Tour.Num() > 0) TourAt = 0;
		}
	}
	if (TourAt >= 0) TickTour(DeltaTime);
	if (!FocusWanted.IsEmpty() && FollowId < 0)
		// own bb1 at once, or a contact like K1 once it has been seen
		for (const FSFTableMarker& M : B->GetMarkers()) if (M.Desig == FocusWanted || M.Label == FocusWanted) { FollowId = M.Id; break; }
	if (FollowId >= 0)
	{
		const TArray<FSFTableMarker> Ms = B->GetMarkers();
		const FSFTableMarker* F = Ms.FindByPredicate([&](const FSFTableMarker& M) { return M.Id == FollowId; });
		if (F) { Center = FVector2D(F->Location.X, F->Location.Y); UpdateMap(); } else { FollowId = -1; FocusWanted.Reset(); }
	}
	if (ToastLeft > 0.f) ToastLeft -= DeltaTime;
	if (ShotInFrames > 0 && --ShotInFrames == 0)
	{
		ShotPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(),
			TEXT("SilentFleet_") + FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")) + TEXT(".png")));
		FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
	}
	else if (ShotInFrames == 0 && !ShotPath.IsEmpty())
	{
		// a frame later, so the note isn't in the picture
		Say(TEXT("Screenshot saved: ") + ShotPath + TEXT("  (paused; Space to resume)"));
		ShotPath.Reset(); ShotInFrames = -1;
	}

	// quit and menu keys work in every state
	const bool bCtrl = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
	if (bCtrl && WasInputKeyJustPressed(EKeys::Q)) { Quit(); return; }
	if (WasInputKeyJustPressed(EKeys::Escape))
	{
		if (bGameMenu) { if (bConfirmExit) bConfirmExit = false; else CloseGameMenu(); }
		else if (bPending) bPending = false;
		else OpenGameMenu();
	}
	if (bGameMenu)
	{
		// the menu is modal: only its buttons answer
		float MX = 0, MY = 0;
		if (GetMousePosition(MX, MY) && WasInputKeyJustReleased(EKeys::LeftMouseButton))
			if (ASFTableHUD* Hud = TableHUD())
				if (const ASFTableHUD::FButton* Btn = Hud->HitButton(FVector2D(MX, MY)))
					if (Btn->Kind == ASFTableHUD::EButton::MenuAction) MenuAction(EMenu(uint8(Btn->Index)));
		bPressed = false;
		return;
	}
	B->FoldKm = 40.0 * (bTableView ? GlassMark * 0.8 : 1.0) * UnitsPerPixel / B->UnitsPerKm; // escorts within ~40 px of their leader fold into it
	if (B->GetExactEnemyStatus() != bExactEnemy) B->SetExactEnemyStatus(bExactEnemy);
	{
		// drop ships that are gone from the selection
		const TArray<FSFTableMarker> Ms = B->GetMarkers();
		SelectedIds.RemoveAll([&](int32 Id) { return !Ms.ContainsByPredicate([&](const FSFTableMarker& M) { return M.Id == Id && M.bOwn; }); });
		if (SelectedId >= 0 && !Ms.ContainsByPredicate([&](const FSFTableMarker& M) { return M.Id == SelectedId; })) SelectedId = SelectedIds.Num() ? SelectedIds[0] : -1;
	}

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
	if (!bCtrl && WasInputKeyJustPressed(EKeys::V)) SetTableView(!bTableView);
	if (!bTableView && WasInputKeyJustPressed(EKeys::T)) TiltTarget = TiltTarget > 0.0 ? 0.0 : TiltMaxDeg; // tilt the table to see the ships' sides
	if (!FMath::IsNearlyEqual(TiltDeg, TiltTarget))
	{
		// lean over smoothly, keeping the screen centre on the same spot of the table
		TiltDeg = FMath::FInterpConstantTo(TiltDeg, TiltTarget, double(DeltaTime), 70.0);
		UpdateMap();
	}
	if (WasInputKeyJustPressed(EKeys::O)) bPanelOpen = !bPanelOpen;
	if (WasInputKeyJustPressed(EKeys::Home)) { FollowId = -1; FocusWanted.Reset(); FitAll(); }
	if (WasInputKeyJustPressed(EKeys::H)) bHelp = !bHelp;
	if (WasInputKeyJustPressed(EKeys::E))
	{
		bExactEnemy = !bExactEnemy;
		Say(bExactEnemy ? TEXT("Testing: enemy hull and shields shown exactly once identified (E to go back to sensor estimates).")
		                : TEXT("Enemy status from sensor estimates again."));
	}
	{
		// WASD and arrow keys pan, about 900 px a second at any zoom
		FVector2D Pan(0, 0);
		if (IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::Up)) Pan.Y -= 1;
		if (IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::Down)) Pan.Y += 1;
		if (IsInputKeyDown(EKeys::A) || IsInputKeyDown(EKeys::Left)) Pan.X -= 1;
		if (IsInputKeyDown(EKeys::D) || IsInputKeyDown(EKeys::Right)) Pan.X += 1;
		if (!bCtrl && !Pan.IsZero())
		{
			FVector2D Px = Pan.GetSafeNormal() * 900.0 * DeltaTime;
			if (bTableView) Px = Px.GetRotated(Around) * GlassLine; // away from you, whichever side you stand on (yaw 90 = facing east)
			Center += FVector2D(-Px.Y * UnitsPerPixel / Map.Tilt, Px.X * UnitsPerPixel); // screen right = east (+Y), screen up = north (+X)
			UpdateMap();
		}
	}
	const TPair<FKey, ESFSpeed> SpeedKeys[] = {{EKeys::Q, ESFSpeed::Quiet}, {EKeys::C, ESFSpeed::Cruise}, {EKeys::F, ESFSpeed::Flank}};
	for (const auto& SK : SpeedKeys)
		if (!bCtrl && WasInputKeyJustPressed(SK.Key) && SelectedId >= 0)
		{
			FString Why;
			if (SelectedIds.Num() > 1) for (int32 Id : SelectedIds) { const FString W1 = B->OrderSpeed(Id, SK.Value); if (!W1.IsEmpty()) Why += W1 + TEXT("\n"); }
			else Why = B->OrderSpeed(SelectedId, SK.Value);
			if (!Why.IsEmpty()) Say(Why);
		}

	if (!bHaveMouse) return;

	ASFTableHUD* Hud = TableHUD();

	// the map under the cursor; off the glass the wheel zooms on the middle
	FVector2D OnMap; const bool bOnMap = ScreenToPicture(Mouse, OnMap);
	const FVector2D ZoomOn = bOnMap ? OnMap : FVector2D(Map.W * 0.5, Map.H * 0.5);
	// wheel: over the plot log it scrolls the log, elsewhere it zooms at the cursor
	const bool bOverLog = Hud && Hud->LogBox.bIsValid && Hud->LogBox.IsInside(Mouse);
	if (WasInputKeyJustPressed(EKeys::MouseScrollUp)) { if (bOverLog) LogSkip = FMath::Min(LogSkip + 3, FMath::Max(B->GetLogCount() - 1, 0)); else ZoomAt(ZoomOn, 1.0 / 1.25); }
	if (WasInputKeyJustPressed(EKeys::MouseScrollDown)) { if (bOverLog) LogSkip = FMath::Max(LogSkip - 3, 0); else ZoomAt(ZoomOn, 1.25); }

	// middle drag pans
	if (WasInputKeyJustPressed(EKeys::MiddleMouseButton) && bOnMap) { bPanning = true; PanLast = OnMap; }
	if (bPanning)
	{
		if (!IsInputKeyDown(EKeys::MiddleMouseButton)) bPanning = false;
		else if (bOnMap) { const FVector2D D = OnMap - PanLast; Center += FVector2D(D.Y * UnitsPerPixel / Map.Tilt, -D.X * UnitsPerPixel); PanLast = OnMap; UpdateMap(); }
	}

	// table view: Alt + left drag looks about, and your head comes back when you let go
	if (bTableView && WasInputKeyJustPressed(EKeys::LeftMouseButton) && (IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt))) { bGlancing = true; GlanceLast = Mouse; }
	if (bGlancing)
	{
		if (!IsInputKeyDown(EKeys::LeftMouseButton)) bGlancing = false;
		else
		{
			const FVector2D D = Mouse - GlanceLast; GlanceLast = Mouse;
			GlanceYaw = FMath::Clamp(GlanceYaw - D.X * 0.08, -60.0, 60.0); GlancePitch = FMath::Clamp(GlancePitch + D.Y * 0.08, -35.0, 45.0);
		}
		return;
	}

	// left button: click selects (or presses a HUD button), drag draws a selection box
	if (WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		bPressed = true; bDragging = false; bBoxing = false; PressPos = LastPos = Mouse;
		bPressOnButton = Hud && Hud->HitButton(Mouse) != nullptr;
	}
	if (bPressed && IsInputKeyDown(EKeys::LeftMouseButton))
	{
		if (FVector2D::Distance(Mouse, PressPos) > 6.0) bDragging = true;
		if (bDragging && !bPressOnButton && !bPending) { bBoxing = true; BoxStart = PressPos; BoxEnd = Mouse; }
		LastPos = Mouse;
	}
	if (bPressed && WasInputKeyJustReleased(EKeys::LeftMouseButton))
	{
		bPressed = false;
		if (bBoxing)
		{
			bBoxing = false;
			const FBox2D Box(FVector2D(FMath::Min(BoxStart.X, Mouse.X), FMath::Min(BoxStart.Y, Mouse.Y)), FVector2D(FMath::Max(BoxStart.X, Mouse.X), FMath::Max(BoxStart.Y, Mouse.Y)));
			const bool bShift = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
			if (!bShift) SelectedIds.Reset();
			for (const FSFTableMarker& M : B->GetMarkers())
			{
				FVector2D At; const FVector2D On = Map.ToScreen(M.Location);
				if (M.bOwn && M.Kind == ESFObjKind::Ship && (!bTableView || FSFTableStand::OnGlass(On)) && PictureToScreen(On, At) && Box.IsInside(At)) SelectedIds.AddUnique(M.Id);
			}
			const int32 Was = SelectedId;
			SelectedId = SelectedIds.Num() ? SelectedIds[0] : -1;
			if (SelectedId != Was) OpenCategory.Reset();
			if (SelectedIds.Num() > 1) Say(FString::Printf(TEXT("%d ships selected: orders go to all of them."), SelectedIds.Num()));
		}
		else if (!bDragging)
		{
			const ASFTableHUD::FButton* Btn = Hud ? Hud->HitButton(Mouse) : nullptr;
			if (!Btn) ClickTable(Mouse);
			else switch (Btn->Kind)
			{
			case ASFTableHUD::EButton::Rate: SetRate(Btn->Rate); break;
			case ASFTableHUD::EButton::Fit: FitAll(); break;
			case ASFTableHUD::EButton::Scope: Scope = ESFScope(uint8(Btn->Index)); OpenCategory.Reset(); bPending = false; break;
			case ASFTableHUD::EButton::Category:
				if (Hud->MenuCategories.IsValidIndex(Btn->Index)) OpenCategory = OpenCategory == Hud->MenuCategories[Btn->Index] ? FString() : Hud->MenuCategories[Btn->Index];
				bPending = false;
				break;
			case ASFTableHUD::EButton::Item:
				if (Hud->MenuItems.IsValidIndex(Btn->Index))
				{
					const FSFMenuItem Item = Hud->MenuItems[Btn->Index];
					if (Item.Target == ESFTargetKind::None) { bPending = false; Issue(Item, SelectionSpec(Hud->MenuSpec), FString()); }
					else { bPending = true; PendingItem = Item; PendingSpec = SelectionSpec(Hud->MenuSpec); }
				}
				break;
			case ASFTableHUD::EButton::Cancel: bPending = false; break;
			case ASFTableHUD::EButton::Collapse: bPanelOpen = !bPanelOpen; break;
			case ASFTableHUD::EButton::GameMenu: OpenGameMenu(); break;
			case ASFTableHUD::EButton::LogLatest: LogSkip = 0; break;
			case ASFTableHUD::EButton::MenuAction: break; // handled while the menu is open
			}
		}
	}

	// right click: course for the selected own ship
	if (WasInputKeyJustPressed(EKeys::RightMouseButton) && SelectedId >= 0 && bOnMap)
	{
		bool bOwn = false;
		for (const FSFTableMarker& M : B->GetMarkers()) if (M.Id == SelectedId) { bOwn = M.bOwn && M.Kind == ESFObjKind::Ship; break; }
		if (bOwn)
		{
			const FString Spec = SelectionSpec(FString());
			const FString Why = Spec.IsEmpty() ? B->OrderMove(SelectedId, Map.ToWorld(OnMap))
			                                   : B->ExecCommand(TEXT("move ") + Spec + TEXT(" ") + B->PointToken(Map.ToWorld(OnMap)));
			if (!Why.IsEmpty()) Say(Why);
		}
	}
}

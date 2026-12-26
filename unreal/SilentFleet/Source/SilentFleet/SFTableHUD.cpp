#include "SFTableHUD.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "RenderUtils.h"
#include "SFBattleManager.h"
#include "EngineUtils.h"
#include "SFShipModels.h"
#include "SFShipRecipes.h"
#include "SFTableController.h"
#include "SFTableStage.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"

namespace
{
	const FLinearColor Table = FLinearColor::FromSRGBColor(FColor(18, 48, 47));
	const FLinearColor Chalk = FLinearColor::FromSRGBColor(FColor(220, 240, 232));
	const FLinearColor Ink = FLinearColor::FromSRGBColor(FColor(227, 239, 233));
	const FLinearColor Dim = FLinearColor::FromSRGBColor(FColor(157, 184, 176));
	const FLinearColor Own = FLinearColor::FromSRGBColor(FColor(124, 200, 255));
	const FLinearColor Foe = FLinearColor::FromSRGBColor(FColor(255, 90, 78));
	const FLinearColor Unknown = FLinearColor::FromSRGBColor(FColor(242, 226, 139));
	const FLinearColor PanelBg = FLinearColor::FromSRGBColor(FColor(10, 23, 24)).CopyWithNewOpacity(0.9f);
	const FLinearColor Amber = FLinearColor::FromSRGBColor(FColor(255, 176, 59));
	const FLinearColor Wreck = FLinearColor::FromSRGBColor(FColor(150, 160, 156));
	const float WreckFadeS = 600.f; // wreck markers fade over ten game minutes

	FLinearColor A(const FLinearColor& C, float Alpha) { return C.CopyWithNewOpacity(C.A * Alpha); }
	FString Pad3(double Deg) { return FString::Printf(TEXT("%03d"), int32(FMath::RoundToInt(Deg)) % 360); }

	// silhouette length on screen (px) and beam as a fraction of length, by type code
	struct FShape { float Len; float Beam; int32 Kind; }; // Kind: 0 hull, 1 flat deck, 2 cigar, 3 diamond, 4 chevron
	FShape ShapeFor(const FString& T)
	{
		if (T == TEXT("BB")) return {34, .17f, 0};
		if (T == TEXT("CV")) return {34, .16f, 1};
		if (T == TEXT("CA")) return {26, .14f, 0};
		if (T == TEXT("CLAA")) return {24, .14f, 0};
		if (T == TEXT("SH")) return {22, .14f, 2};
		if (T == TEXT("SK")) return {24, .14f, 2};
		if (T == TEXT("DD")) return {19, .12f, 0};
		if (T == TEXT("DE")) return {17, .13f, 0};
		if (T == TEXT("FF")) return {14, .13f, 0};
		if (T == TEXT("CVT")) return {11, .22f, 3};
		if (T == TEXT("GB")) return {9, .30f, 4};
		return {10, .35f, 4}; // aircraft and anything new
	}
	int32 TypeRank(const FString& T)
	{
		static const TCHAR* Order[] = {TEXT("CV"), TEXT("BB"), TEXT("SH"), TEXT("SK"), TEXT("CA"), TEXT("CLAA"), TEXT("DD"), TEXT("DE"), TEXT("FF"), TEXT("CVT"), TEXT("GB")};
		for (int32 i = 0; i < UE_ARRAY_COUNT(Order); ++i) if (T == Order[i]) return i;
		return 99;
	}
}

void ASFTableHUD::Line(double X0, double Y0, double X1, double Y1, const FLinearColor& Col, float Thick)
{
	if (!bMarks) return;
	Thick *= LineK;
	if (bWorldTable && Col.A < 0.999f && Canvas)
	{
		// over 3D ships, a faded line must really be see-through: draw it as a thin translucent quad
		const FVector2D A0(X0, Y0), A1(X1, Y1), D = A1 - A0; const double L = D.Size(); if (L < 0.01) return;
		const FVector2D N = FVector2D(-D.Y, D.X) / L * (Thick * 0.5);
		TArray<FCanvasUVTri> Tris; FCanvasUVTri T; T.V0_Color = T.V1_Color = T.V2_Color = Col;
		T.V0_Pos = A0 + N; T.V1_Pos = A1 + N; T.V2_Pos = A1 - N; Tris.Add(T);
		T.V0_Pos = A0 + N; T.V1_Pos = A1 - N; T.V2_Pos = A0 - N; Tris.Add(T);
		FCanvasTriangleItem Item(Tris, GWhiteTexture); Item.BlendMode = SE_BLEND_Translucent; Canvas->DrawItem(Item);
		return;
	}
	// canvas lines draw opaque, so fade toward the table colour instead of using alpha
	const FLinearColor C = Col.A >= 0.999f ? Col : FMath::Lerp(Table, Col.CopyWithNewOpacity(1.f), Col.A).CopyWithNewOpacity(1.f);
	DrawLine(float(X0), float(Y0), float(X1), float(Y1), C, Thick);
}

const ASFTableHUD::FButton* ASFTableHUD::HitButton(const FVector2D& P) const
{
	for (const FButton& B : Buttons) if (B.Box.IsInside(P)) return &B;
	return nullptr;
}

void ASFTableHUD::Button(float X, float Y, float BW, float BH, const FString& Text, bool bOn, EButton Kind, int32 Index, float Rate, UFont* Font, bool bLeft)
{
	if (!Font) Font = GEngine->GetMediumFont();
	const float Scale = Font == GEngine->GetMediumFont() ? 0.85f : 1.f;
	float TW, TH; GetTextSize(Text, TW, TH, Font, Scale);
	DrawRect(bOn ? FLinearColor::FromSRGBColor(FColor(29, 77, 99)) : FLinearColor::FromSRGBColor(FColor(23, 58, 59)), X, Y, BW, BH);
	if (bOn) Outline({{X, Y}, {X + BW, Y}, {X + BW, Y + BH}, {X, Y + BH}}, Own, 1.f);
	DrawText(Text, Ink, bLeft ? X + 10 : X + (BW - TW) * 0.5f, Y + (BH - TH) * 0.5f, Font, Scale);
	FButton B; B.Box = FBox2D(FVector2D(X, Y), FVector2D(X + BW, Y + BH)); B.Kind = Kind; B.Index = Index; B.Rate = Rate;
	Buttons.Add(B);
}

float ASFTableHUD::DrawMenu(float X, float Y, float PW)
{
	ASFTableController* PC = Cast<ASFTableController>(GetOwningPlayerController());
	ASFBattleManager* B = PC ? PC->Battle() : nullptr;
	MenuItems.Reset(); MenuCategories.Reset(); MenuSpec.Reset(); MenuTitle.Reset();
	if (!B) return Y;
	MenuItems = B->GetMenu(PC->SelectedId, PC->Scope, MenuTitle, MenuSpec);
	for (const FSFMenuItem& I : MenuItems) MenuCategories.AddUnique(I.Category);

	// rough height first, so the panel sits behind everything
	int32 Rows = MenuCategories.Num();
	for (const FSFMenuItem& I : MenuItems) if (I.Category == PC->OpenCategory) ++Rows;
	const float H = 86 + Rows * 30 + (PC->bPending ? 64 : 0);
	Panel(X, Y, PW, H);
	DrawText(TEXT("Orders"), Dim, X + 12, Y + 8, GEngine->GetSmallFont());
	static const TCHAR* Scopes[] = {TEXT("Ship"), TEXT("Unit"), TEXT("Task group")};
	float BX = X + 12;
	for (int32 i = 0; i < 3; ++i) { const float BW = i == 2 ? 104 : 70; Button(BX, Y + 26, BW, 28, Scopes[i], uint8(PC->Scope) == i, EButton::Scope, i); BX += BW + 6; }
	DrawText(MenuTitle, Ink, X + 12, Y + 58, GEngine->GetSmallFont());
	float RY = Y + 82;
	if (MenuItems.Num() == 0) { DrawText(TEXT("No orders this selection can be given right now."), Dim, X + 12, RY, GEngine->GetSmallFont()); return RY + 30; }
	for (int32 c = 0; c < MenuCategories.Num(); ++c)
	{
		const bool bOpen = MenuCategories[c] == PC->OpenCategory;
		Button(X + 12, RY, PW - 24, 26, (bOpen ? TEXT("- ") : TEXT("+ ")) + MenuCategories[c], bOpen, EButton::Category, c, 0.f, GEngine->GetSmallFont(), true);
		RY += 30;
		if (!bOpen) continue;
		for (int32 i = 0; i < MenuItems.Num(); ++i)
		{
			if (MenuItems[i].Category != MenuCategories[c]) continue;
			FString T = MenuItems[i].Label;
			if (MenuItems[i].Target == ESFTargetKind::Contact) T += TEXT("  > contact");
			else if (MenuItems[i].Target == ESFTargetKind::Point) T += TEXT("  > point");
			else if (MenuItems[i].Target != ESFTargetKind::None) T += TEXT("  > ship");
			const bool bThis = PC->bPending && PC->PendingItem.Label == MenuItems[i].Label;
			Button(X + 28, RY, PW - 40, 26, T, bThis, EButton::Item, i, 0.f, GEngine->GetSmallFont(), true);
			RY += 30;
		}
	}
	if (PC->bPending)
	{
		static const TCHAR* Ask[] = {TEXT(""), TEXT("Click a contact on the table"), TEXT("Click one of your ships"), TEXT("Click a point on the table"), TEXT("Click a ship in this unit")};
		DrawText(Ask[uint8(PC->PendingItem.Target)], Unknown, X + 12, RY + 4, GEngine->GetSmallFont());
		Button(X + 12, RY + 28, 90, 26, TEXT("Cancel"), false, EButton::Cancel, 0, 0.f, GEngine->GetSmallFont());
		RY += 64;
	}
	return RY;
}

void ASFTableHUD::Panel(float X, float Y, float W, float H) { DrawRect(PanelBg, X, Y, W, H); }

void ASFTableHUD::Ring(const FVector2D& C, double R, const FLinearColor& Col, bool bDashed, const FString& Text)
{
	if (R < 3.0) return;
	const int32 N = 96;
	for (int32 i = 0; i < N; ++i)
	{
		if (bDashed && (i & 1)) continue;
		const double A0 = 2 * PI * i / N, A1 = 2 * PI * (i + 1) / N;
		Line(C.X + R * FMath::Cos(A0), C.Y + R * TiltY * FMath::Sin(A0), C.X + R * FMath::Cos(A1), C.Y + R * TiltY * FMath::Sin(A1), Col, 1.2f); // a circle on the table
	}
	if (!Text.IsEmpty() && R > 30.0) Words(Text, Col, FVector2D(C.X + R * 0.707, C.Y - R * TiltY * 0.707), FVector2D(3, -16), GEngine->GetSmallFont());
}

void ASFTableHUD::Fill(const TArray<FVector2D>& Poly, const FVector2D& About, const FLinearColor& Col)
{
	if (!bMarks || Poly.Num() < 3 || !Canvas) return;
	TArray<FCanvasUVTri> Tris;
	for (int32 i = 0; i < Poly.Num(); ++i)
	{
		FCanvasUVTri T;
		T.V0_Pos = About; T.V1_Pos = Poly[i]; T.V2_Pos = Poly[(i + 1) % Poly.Num()];
		T.V0_Color = T.V1_Color = T.V2_Color = Col;
		Tris.Add(T);
	}
	FCanvasTriangleItem Item(Tris, GWhiteTexture);
	Item.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Item);
}

void ASFTableHUD::Outline(const TArray<FVector2D>& Poly, const FLinearColor& Col, float Thick)
{
	for (int32 i = 0; i < Poly.Num(); ++i) { const FVector2D& P = Poly[i]; const FVector2D& Q = Poly[(i + 1) % Poly.Num()]; Line(P.X, P.Y, Q.X, Q.Y, Col, Thick); }
}

void ASFTableHUD::Ship(const FSFTableMarker& M, const FVector2D& P, const FLinearColor& Col, float Alpha)
{
	if (!bMarks) return;
	const FShape S = ShapeFor(M.TypeCode);
	const float Len = ShipLenPx(M), k = Len / S.Len;
	const float h = Len * 0.5f, b = Len * S.Beam;
	TArray<FVector2D> L; // local outline, bow along +x
	switch (S.Kind)
	{
	case 1: L = {{-h, -b}, {h * .7f, -b}, {h, -b * .3f}, {h, b * .3f}, {h * .7f, b}, {-h, b}}; break;
	case 2: for (int32 i = 0; i < 16; ++i) { const float a = 2 * PI * i / 16; L.Add({h * FMath::Cos(a), (b * 1.1f + 1) * FMath::Sin(a)}); } break;
	case 3: L = {{h, 0}, {0, -b}, {-h, 0}, {0, b}}; break;
	case 4: L = {{h, 0}, {-h, -b}, {-h * .4f, 0}, {-h, b}}; break;
	default: L = {{h, 0}, {h * .35f, -b}, {-h * .85f, -b}, {-h, -b * .6f}, {-h, b * .6f}, {-h * .85f, b}, {h * .35f, b}};
	}
	// compass heading -> screen: 0 = up, 90 = right
	const float Rad = FMath::DegreesToRadians(M.Heading);
	const FVector2D Fwd(FMath::Sin(Rad), -FMath::Cos(Rad) * TiltY), Side(FMath::Cos(Rad), FMath::Sin(Rad) * TiltY); // on the (tilted) table
	TArray<FVector2D> Poly;
	for (const FVector2D& V : L) Poly.Add(P + Fwd * V.X + Side * V.Y);
	Fill(Poly, P, A(Col, 0.27f * Alpha));
	if (M.bCloaked) { for (int32 i = 0; i < Poly.Num(); i += 2) { const FVector2D& Q = Poly[(i + 1) % Poly.Num()]; Line(Poly[i].X, Poly[i].Y, Q.X, Q.Y, A(Col, Alpha), 1.5f); } }
	else Outline(Poly, A(Col, Alpha));
	// turret dots and deck details
	auto Dot = [&](float F, float R0) { const float R = R0 * k; DrawRect(A(Col, Alpha), P.X + Fwd.X * F * h - R, P.Y + Fwd.Y * F * h - R, 2 * R, 2 * R); };
	if (M.TypeCode == TEXT("BB")) { Dot(.45f, 2.2f); Dot(.2f, 2.2f); Dot(-.5f, 2.2f); }
	else if (M.TypeCode == TEXT("CA")) { Dot(.4f, 1.8f); Dot(-.45f, 1.8f); }
	else if (M.TypeCode == TEXT("DD")) { Dot(.4f, 1.5f); Dot(-.5f, 1.5f); }
	else if (M.TypeCode == TEXT("CLAA")) Ring(P, 3.2 * k, A(Col, Alpha), false, FString());
	else if (M.TypeCode == TEXT("CV")) { const FVector2D A0 = P - Fwd * h * .8f, A1 = P + Fwd * h * .6f; Line(A0.X, A0.Y, A1.X, A1.Y, A(Col, 0.6f * Alpha), 1.f); }
	// heading tick for own ships
	if (M.bOwn)
	{
		const FVector2D T0 = P + Fwd * (h + 4 * LineK), T1 = P + Fwd * (h + 16 * LineK);
		Line(T0.X, T0.Y, T1.X, T1.Y, A(Col, 0.6f * Alpha), 1.f);
	}
}

float ASFTableHUD::ModelBlendFor(const FSFTableMarker& M) const
{
	if (!bWorldTable || !SFShips::ShowsModel(M.bOwn, M.Kind == ESFObjKind::Ship, M.Level == ESFContactLevel::Identified, M.bLost, M.TypeCode)) return 0.f;
	return SFShips::ModelBlend(float(M.LengthKm * PxPerKm));
}

float ASFTableHUD::ShipLenPx(const FSFTableMarker& M) const
{
	return FMath::Max(ShapeFor(M.TypeCode).Len * MarkK, float(M.LengthKm * PxPerKm));
}

void ASFTableHUD::Torpedo(const FSFTableMarker& M, const FVector2D& P, const FLinearColor& Col, float Alpha)
{
	if (!bMarks) return;
	// a slim dart along its heading with a wake behind it, so torpedoes read as torpedoes, not specks
	const float Rad = FMath::DegreesToRadians(M.Heading);
	const FVector2D Fwd(FMath::Sin(Rad), -FMath::Cos(Rad) * TiltY), Side(FMath::Cos(Rad), FMath::Sin(Rad) * TiltY); // on the (tilted) table
	const float K = MarkK * 0.8f + 0.2f; // 1 in the plot
	const TArray<FVector2D> Dart = {P + Fwd * (7.f * K), P + (Side * 3.5f - Fwd * 5.f) * K, P - Fwd * (2.5f * K), P - (Side * 3.5f + Fwd * 5.f) * K};
	Fill(Dart, P, A(Col, 0.85f * Alpha));
	Outline(Dart, A(Col, Alpha), 1.2f);
	for (int32 i = 0; i < 4; ++i)
	{
		const FVector2D U = P - Fwd * ((8.f + i * 5.f) * K), V = P - Fwd * ((10.5f + i * 5.f) * K);
		Line(U.X, U.Y, V.X, V.Y, A(Col, (0.6f - i * 0.13f) * Alpha), 1.2f);
	}
}

void ASFTableHUD::StatusBars(float X, float Y, float BW, const FSFTableMarker& M, float Alpha)
{
	// hull (red) over shields (blue); rough estimates are drawn dimmer than a close look
	const float Al = (M.StatusLevel >= 2 ? 0.95f : 0.6f) * Alpha;
	DrawRect(A(Foe, 0.18f * Alpha), X, Y, BW, 3.f);
	DrawRect(A(Foe, Al), X, Y, BW * FMath::Clamp(M.HullEst, 0.f, 1.f), 3.f);
	if (M.ShieldEst >= 0.f)
	{
		DrawRect(A(Own, 0.18f * Alpha), X, Y + 4, BW, 3.f);
		DrawRect(A(Own, Al), X, Y + 4, BW * FMath::Clamp(M.ShieldEst, 0.f, 1.f), 3.f);
	}
}

void ASFTableHUD::DrawHelp(float W, float H)
{
	static const TCHAR* Keys[][2] = {
		{TEXT("Click"), TEXT("select a ship or contact")},
		{TEXT("Shift+click"), TEXT("add or remove one of your ships")},
		{TEXT("Left drag"), TEXT("box-select your ships; orders go to all of them")},
		{TEXT("Right click"), TEXT("course for the selected ships")},
		{TEXT("WASD, arrows"), TEXT("pan (or drag with the middle button)")},
		{TEXT("Wheel"), TEXT("zoom at the cursor; over the plot log, scroll it")},
		{TEXT("Home"), TEXT("fit everything")},
		{TEXT("Space"), TEXT("pause / run")},
		{TEXT("1 - 6"), TEXT("pause, 1x, 10x, 60x, 300x, 600x")},
		{TEXT("Q  C  F"), TEXT("quiet, cruise, flank speed")},
		{TEXT("R  G"), TEXT("all radar rings, all gun rings")},
		{TEXT("N"), TEXT("names")},
		{TEXT("V"), TEXT("stand beside the table / straight-down plot")},
		{TEXT("Z  X"), TEXT("walk around the table, left and right")},
		{TEXT("Alt+drag"), TEXT("look around the room (table view)")},
		{TEXT("T"), TEXT("tilt the straight-down plot to see the ships' sides")},
		{TEXT("O"), TEXT("fold the orders panel")},
		{TEXT("E"), TEXT("exact enemy damage (testing)")},
		{TEXT("Hover"), TEXT("shows a label left out where ships bunch up")},
		{TEXT("Esc"), TEXT("cancel a waiting order, else the game menu")},
		{TEXT("Ctrl+Q"), TEXT("quit")},
	};
	// draw what is already queued first, so table text can't show through the panel
	if (Canvas && Canvas->Canvas) Canvas->Canvas->Flush_GameThread(true);
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f), 0, 0, W, H - 32);
	const int32 N = UE_ARRAY_COUNT(Keys);
	const float PW = 520.f, PH = 54.f + N * 24.f, X = (W - PW) * 0.5f, Y = FMath::Max(60.f, (H - PH) * 0.5f);
	DrawRect(PanelBg.CopyWithNewOpacity(1.f), X, Y, PW, PH);
	DrawText(TEXT("Keys and mouse"), Ink, X + 16, Y + 12, GEngine->GetMediumFont());
	for (int32 i = 0; i < N; ++i)
	{
		DrawText(Keys[i][0], Ink, X + 16, Y + 44 + i * 24, GEngine->GetSmallFont());
		DrawText(Keys[i][1], Dim, X + 150, Y + 44 + i * 24, GEngine->GetSmallFont());
	}
}

bool ASFTableHUD::Label(const FVector2D& PicAt, float Offset, const FString& Top, const FString& Sub, const FLinearColor& Col, float Alpha, bool bMust, const FSFTableMarker* Bars)
{
	if (!bWords) return true;
	FVector2D P, Beside;
	if (!Eye(PicAt, P)) return false;
	// the gap to the ship shrinks with distance; measured across the view, whichever side of the table you stand on
	if (LineK != 1.f || MarkK != 1.f)
	{
		double Reach = 0.0;
		for (const FVector2D& D : {FVector2D(Offset, 0), FVector2D(0, Offset)}) if (Eye(PicAt + D, Beside) || Eye(PicAt - D, Beside)) Reach = FMath::Max(Reach, FMath::Abs(Beside.X - P.X));
		Offset = float(FMath::Max(Reach, 8.0));
	}
	TGuardValue<bool> Marks(bMarks, true); TGuardValue<float> Thin(LineK, 1.f); // its leader line is drawn on the monitor
	float W1, H1, W2 = 0, H2 = 0;
	GetTextSize(Top, W1, H1, GEngine->GetMediumFont(), 0.9f);
	if (!Sub.IsEmpty()) GetTextSize(Sub, W2, H2, GEngine->GetSmallFont());
	const bool bBars = Bars && Bars->StatusLevel > 0 && Bars->HullEst >= 0.f;
	const FVector2D Size(FMath::Max3(W1, W2, bBars ? 40.f : 0.f), 17 + H2 + (bBars ? 10.f : 0.f));
	// first free slot: right of the ship, stepped below and above, then the same on its left
	static const float Steps[] = {0.f, 1.f, -1.f, 2.f, -2.f, 3.f};
	FVector2D Min(P.X + Offset, P.Y - 14); bool bPlaced = false;
	for (int32 Side = 0; Side < 2 && !bPlaced; ++Side)
		for (float S : Steps)
		{
			const FVector2D Try(Side == 0 ? P.X + Offset : P.X - Offset - Size.X, P.Y - 14 + S * (Size.Y + 2));
			const FBox2D Box(Try, Try + Size);
			if (Placed.ContainsByPredicate([&](const FBox2D& O) { return O.Intersect(Box); })) continue;
			Min = Try; bPlaced = true; break;
		}
	// no room: leave it out rather than pile it on others (hover or select the ship to see it)
	if (!bPlaced && !bMust) return false;
	Placed.Add(FBox2D(Min, Min + Size));
	const bool bLeft = Min.X < P.X;
	const FVector2D Near(bLeft ? Min.X + Size.X + 2 : Min.X - 2, FMath::Clamp(P.Y, Min.Y + 4, Min.Y + Size.Y - 4));
	if (FMath::Abs(Min.Y + 14 - P.Y) > 1.f) Line(P.X + (bLeft ? -Offset : Offset) * 0.6f, P.Y, Near.X, Near.Y, A(Col, 0.5f * Alpha), 1.f); // leader line
	DrawRect(PanelBg.CopyWithNewOpacity(0.92f), Min.X - 3, Min.Y - 1, Size.X + 6, Size.Y + 2);
	DrawText(Top, A(Col, Alpha), Min.X, Min.Y, GEngine->GetMediumFont(), 0.9f);
	if (!Sub.IsEmpty()) DrawText(Sub, A(Dim, Alpha), Min.X, Min.Y + 17, GEngine->GetSmallFont());
	if (bBars) StatusBars(Min.X, Min.Y + Size.Y - 8, FMath::Min(Size.X, 60.f), *Bars, Alpha);
	return true;
}

bool ASFTableHUD::Eye(const FVector2D& P, FVector2D& Out) const
{
	Out = P;
	const ASFTableController* PC = Cast<ASFTableController>(GetOwningPlayerController());
	if (!PC || !PC->bTableView) return true;
	return FSFTableStand::OnGlass(P) && PC->Stand.GlassToScreen(P, Out);
}

void ASFTableHUD::Words(const FString& T, const FLinearColor& Col, const FVector2D& P, const FVector2D& Off, UFont* Font)
{
	FVector2D S;
	if (bWords && Eye(P, S)) DrawText(T, Col, S.X + Off.X, S.Y + Off.Y, Font);
}

ASFTableHUD::ASFTableHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork; // after the controller has moved the map and the battle has stepped
}

void ASFTableHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ASFTableController* PC = Cast<ASFTableController>(GetOwningPlayerController());
	ASFBattleManager* B = PC ? PC->Battle() : nullptr;
	TActorIterator<ASFTableStage> Stage(GetWorld());
	if (!B || !PC->bTableView || !Stage || !Stage->GlassTarget()) return;
	UCanvas* Pic = nullptr; FVector2D Size; FDrawToRenderTargetContext Context;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, Stage->GlassTarget(), Pic, Size, Context);
	if (Pic)
	{
		TGuardValue<TObjectPtr<UCanvas>> Swap(Canvas, Pic); // everything below draws on the glass
		bMarks = true; bWords = false; bWorldTable = false;
		LineK = ASFTableController::GlassLine; MarkK = ASFTableController::GlassMark;
		DrawRect(Table, 0, 0, Size.X, Size.Y);
		DrawPlot(PC, B, B->GetMarkers());
		LineK = MarkK = 1.f; bWords = true;
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
	Stage->GlassTarget()->UpdateResourceImmediate(false); // the canvas only writes the full-size picture: remake its smaller copies
}

void ASFTableHUD::DrawPlot(ASFTableController* PC, ASFBattleManager* B, const TArray<FSFTableMarker>& Markers)
{
	const FSFTableMap& Map = PC->Map;
	const double SpanUU = 10.0 * B->UnitsPerKm;
	PxPerKm = B->UnitsPerKm / Map.UnitsPerPixel;
	TiltY = float(Map.Tilt);
	const float W = Map.W, H = Map.H;

	// grid every 1/5/10/25/50 spans, heavier every fifth line
	double Step = 100.0;
	for (double S : {1.0, 5.0, 10.0, 25.0, 50.0}) if (S * SpanUU / Map.UnitsPerPixel >= 40.0 * LineK) { Step = S; break; }
	const double G = Step * SpanUU;
	const FVector TL = Map.ToWorld(FVector2D(0, 0)), BR = Map.ToWorld(FVector2D(W, H));
	for (double Y = FMath::FloorToDouble(TL.Y / G) * G; Y <= BR.Y; Y += G)
	{
		const float X = Map.ToScreen(FVector(0, Y, 0)).X;
		const bool bMajor = FMath::IsNearlyZero(FMath::Fmod(FMath::Abs(Y) + 1, G * 5) - 1, 2.0);
		Line(X, 0, X, H, A(Chalk, bMajor ? 0.09f : 0.035f));
	}
	for (double X = FMath::FloorToDouble(BR.X / G) * G; X <= TL.X; X += G)
	{
		const float Y = Map.ToScreen(FVector(X, 0, 0)).Y;
		const bool bMajor = FMath::IsNearlyZero(FMath::Fmod(FMath::Abs(X) + 1, G * 5) - 1, 2.0);
		Line(0, Y, W, Y, A(Chalk, bMajor ? 0.09f : 0.035f));
	}

	const FSFTableMarker* Sel = nullptr;
	for (const FSFTableMarker& M : Markers) if (M.Id == PC->SelectedId) Sel = &M;
	auto IsSel = [&](const FSFTableMarker& M) { return &M == Sel || PC->SelectedIds.Contains(M.Id); };

	// wrecks: a dim hull and a cross where a ship died, fading over ten game minutes
	for (const FSFWreck& K : B->GetWrecks())
	{
		const float Fade = 1.f - K.AgeSeconds / WreckFadeS;
		if (Fade <= 0.f) continue;
		const FVector2D P = Map.ToScreen(K.Location);
		if (P.X < -60 || P.Y < -60 || P.X > W + 60 || P.Y > H + 60) continue;
		FSFTableMarker Hulk; Hulk.TypeCode = K.TypeCode; Hulk.Heading = K.Heading; Hulk.bOwn = false;
		Hulk.Kind = ESFObjKind::Ship; Hulk.LengthKm = float(SFShips::LengthKm(K.TypeCode)); Hulk.bOwn = true; // own: so its model counts as seen
		const float Hb = ModelBlendFor(Hulk); Hulk.bOwn = false;
		const float Al = 0.25f + 0.55f * Fade, Cr = 7.f * LineK;
		if (Hb < 1.f) Ship(Hulk, P, Wreck, Al * (1.f - Hb));
		Line(P.X - Cr, P.Y - Cr, P.X + Cr, P.Y + Cr, A(K.bOwn ? Own : Foe, Al), 1.5f);
		Line(P.X - Cr, P.Y + Cr, P.X + Cr, P.Y - Cr, A(K.bOwn ? Own : Foe, Al), 1.5f);
		if (PC->bNames && Fade > 0.3f) Words(TEXT("wreck ") + K.Label, A(Wreck, Al), P, FVector2D(12, 6), GEngine->GetSmallFont());
	}

	// rings
	for (const FSFTableMarker& M : Markers)
	{
		if (!M.bOwn || M.Kind != ESFObjKind::Ship) continue;
		const FVector2D P = Map.ToScreen(M.Location);
		const bool bSel = &M == Sel;
		if (PC->bAllRadar || bSel) Ring(P, M.RadarKm * PxPerKm, A(Own, bSel ? 0.55f : 0.14f), false, bSel ? TEXT("radar") : FString());
		if (PC->bAllGuns || bSel) Ring(P, M.GunKm * PxPerKm, A(Ink, bSel ? 0.45f : 0.3f), true, bSel ? TEXT("guns") : FString());
		// an attack order fires out to maximum range: a faint ring past the effective one
		if ((PC->bAllGuns || bSel) && M.GunMaxKm > M.GunKm) Ring(P, M.GunMaxKm * PxPerKm, A(Ink, bSel ? 0.2f : 0.12f), true, bSel ? TEXT("guns, max") : FString());
		if (bSel && M.AirRadarKm > M.RadarKm) Ring(P, M.AirRadarKm * PxPerKm, A(Own, 0.35f), true, TEXT("air radar"));
		if (bSel && M.HearingKm > 0) Ring(P, M.HearingKm * PxPerKm, A(Unknown, 0.6f), true, TEXT("hearing"));
	}
	// enemy gun reach, for identified ships: on the one you select, or all of them with G
	for (const FSFTableMarker& M : Markers)
	{
		if (M.bOwn || M.Kind != ESFObjKind::Ship || M.bLost || M.GunKm <= 0.f) continue;
		const bool bSel = &M == Sel;
		if (!bSel && !PC->bAllGuns) continue;
		const FVector2D P = Map.ToScreen(M.Location);
		Ring(P, M.GunKm * PxPerKm, A(Foe, bSel ? 0.55f : 0.3f), true, bSel ? TEXT("their guns") : FString());
		if (M.GunMaxKm > M.GunKm) Ring(P, M.GunMaxKm * PxPerKm, A(Foe, bSel ? 0.25f : 0.14f), true, bSel ? TEXT("their guns, max") : FString());
	}
	// courses
	for (const FSFTableMarker& M : Markers)
	{
		if (!M.bHasCourse) continue;
		const FVector2D S0 = Map.ToScreen(M.Location), Q = Map.ToScreen(M.CourseTo);
		const double Gap = ShipLenPx(M) * 0.5 + 12 * LineK;
		if (FVector2D::Distance(S0, Q) <= Gap) continue;
		const FVector2D P = S0 + (Q - S0).GetSafeNormal() * Gap;
		const double Len = FVector2D::Distance(P, Q); const int32 N = FMath::Max(1, int32(Len / (8 * LineK)));
		for (int32 i = 0; i < N; i += 2) { const FVector2D U = FMath::Lerp(P, Q, double(i) / N), V = FMath::Lerp(P, Q, double(i + 1) / N); Line(U.X, U.Y, V.X, V.Y, A(Own, 0.7f), 1.2f); }
		Ring(Q, 5 * LineK, A(Own, 0.7f), false, FString());
	}

	// contacts, then own forces on top
	for (int32 Pass = 0; Pass < 2; ++Pass)
		for (const FSFTableMarker& M : Markers)
		{
			if (M.bOwn != (Pass == 1) || M.FoldedInto >= 0) continue;
			const FVector2D P = Map.ToScreen(M.Location);
			if (P.X < -60 || P.Y < -60 || P.X > W + 60 || P.Y > H + 60) continue;
			const float Alpha = M.bLost ? 0.45f : 1.f;
			const bool bHover = FVector2D::Distance(P, MouseAt) < FMath::Max(16.f * LineK, ShipLenPx(M) * 0.5f);
			if (M.Kind == ESFObjKind::Torpedo) { Torpedo(M, P, M.bOwn ? Own : Foe, Alpha); continue; }
			if (!M.bOwn && M.TypeCode == TEXT("?"))
			{
				const float Dm = 13.f * (0.3f + 0.7f * MarkK); // 13 px in the plot
				const TArray<FVector2D> D = {P + FVector2D(0, -Dm), P + FVector2D(Dm, 0), P + FVector2D(0, Dm), P + FVector2D(-Dm, 0)};
				Outline(D, A(Unknown, Alpha), 1.6f);
				Fill(D, P, A(Unknown, 0.35f * Alpha)); // filled yellow diamond = unidentified
				Label(P, Dm + 5 * LineK, M.Label, PC->bNames ? M.SubLabel : FString(), Unknown, Alpha, IsSel(M) || bHover);
			}
			else
			{
				const FLinearColor& Col = M.bOwn ? Own : Foe;
				const float Mb = ModelBlendFor(M);
				if (Mb < 1.f) Ship(M, P, Col, Alpha * (1.f - Mb)); // the silhouette gives way to the 3D ship up close
				const float Off = ShipLenPx(M) * 0.5f + 8 * LineK;
				if (M.bOwn && M.bOffOrders)
				{
					// the captain is doing something other than the order: amber ring and a mark
					Ring(P, Off + 5 * LineK, A(Amber, 0.9f), false, FString());
					FVector2D Mk;
					if (bWords && Eye(FVector2D(P.X, P.Y - (Off + 5 * LineK) * TiltY), Mk)) // above the ring (squeezed when tilted), clear of labels
					{
						DrawText(TEXT("!"), Amber, Mk.X - 3, Mk.Y - 25, GEngine->GetMediumFont());
						Placed.Add(FBox2D(FVector2D(Mk.X - 6, Mk.Y - 25), FVector2D(Mk.X + 8, Mk.Y - 5)));
					}
				}
				if (M.FoldedTypes.Num())
				{
					TArray<FString> T = M.FoldedTypes; T.Sort([](const FString& X, const FString& Y) { return TypeRank(X) < TypeRank(Y); });
					Ring(P, Off + 2 * LineK, A(Own, 0.7f), true, FString());
					Label(P, Off + 6 * LineK, FString::Printf(TEXT("%s  +%d"), *M.Label, T.Num()), PC->bNames ? M.UnitLabel + TEXT(" · with ") + FString::Join(T, TEXT(" ")) : FString(), Col, Alpha, IsSel(M) || bHover);
				}
				else
				{
					FString Sub = M.SubLabel; if (M.bCloaked) Sub += TEXT(" (cloaked)");
					// enemy damage bars ride inside the label, so they move with it and drop out with it
					Label(P, Off, M.Kind == ESFObjKind::Air && M.bOwn ? M.Label + TEXT(" · ") + M.TypeCode : M.Label, PC->bNames ? Sub : FString(), Col, Alpha, IsSel(M) || bHover,
					      !M.bOwn && M.Kind == ESFObjKind::Ship ? &M : nullptr);
				}
			}
			if (IsSel(M)) Ring(P, ShipLenPx(M) * 0.5f + 6 * LineK, &M == Sel ? FLinearColor::White : A(FLinearColor::White, 0.6f), false, FString());
		}
	// effects over the ships: engine glow, hits, smoke, weapons fire
	if (bMarks)
	{
		const double Now = GetWorld()->GetRealTimeSeconds();
		Effects.Update(*B, Markers, Now);
		Effects.Draw(Canvas, Map, PxPerKm, Markers, B->GetWrecks(), Now, bWorldTable, LineK);
	}
	// torpedo groups: one label per cluster, "TORP x4"
	if (bWords)
	{
		TArray<bool> Done; Done.Init(false, Markers.Num());
		for (int32 i = 0; i < Markers.Num(); ++i)
		{
			if (Done[i] || Markers[i].Kind != ESFObjKind::Torpedo) continue;
			const FVector2D P = Map.ToScreen(Markers[i].Location);
			int32 N = 0; FVector2D Sum(0, 0);
			for (int32 j = i; j < Markers.Num(); ++j)
				if (!Done[j] && Markers[j].Kind == ESFObjKind::Torpedo && Markers[j].bOwn == Markers[i].bOwn && FVector2D::Distance(Map.ToScreen(Markers[j].Location), P) < 40.f * LineK)
				{ Done[j] = true; ++N; Sum += Map.ToScreen(Markers[j].Location); }
			FVector2D C = Sum / float(N);
			if (C.X < 0 || C.Y < 0 || C.X > W || C.Y > H || !Eye(C, C)) continue;
			// beside the spread where there is room; left out where it would sit on a label
			const FString T = N > 1 ? FString::Printf(TEXT("TORP x%d"), N) : FString(TEXT("TORP"));
			float TW, TH; GetTextSize(T, TW, TH, GEngine->GetSmallFont());
			static const FVector2D Spots[] = {FVector2D(10, -18), FVector2D(-10, -18), FVector2D(10, 6), FVector2D(-10, 6)};
			for (const FVector2D& S : Spots)
			{
				const FVector2D Min(S.X > 0 ? C.X + S.X : C.X + S.X - TW, C.Y + S.Y);
				const FBox2D Box(Min, Min + FVector2D(TW, TH));
				if (Placed.ContainsByPredicate([&](const FBox2D& O) { return O.Intersect(Box); })) continue;
				Placed.Add(Box);
				DrawText(T, Markers[i].bOwn ? Own : Foe, Min.X, Min.Y, GEngine->GetSmallFont());
				break;
			}
		}
	}
	// scale bar and north mark: bottom right in the plot; on the glass at the middle of the south edge, as the corners near you
	// lie outside the view, and shortened to stay on it up close
	{
		const bool bGlass = LineK > 1.f;
		double Spans = Step;
		if (bGlass) while (Spans * SpanUU / Map.UnitsPerPixel > W * 0.3) Spans *= 0.5;
		const float Bar = float(Spans * SpanUU / Map.UnitsPerPixel), X0 = bGlass ? (W - Bar) * 0.5f : W - Bar - 24, Y0 = H - (bGlass ? 24 * LineK : 70);
		Line(X0, Y0 - 5 * LineK, X0, Y0, Ink, 2); Line(X0, Y0, X0 + Bar, Y0, Ink, 2); Line(X0 + Bar, Y0, X0 + Bar, Y0 - 5 * LineK, Ink, 2);
		const FString T = FString::Printf(TEXT("%g %s"), Spans, Spans <= 1.0 ? TEXT("span") : TEXT("spans"));
		float TW, TH; GetTextSize(T, TW, TH, GEngine->GetSmallFont());
		Words(T, Ink, FVector2D(X0 + Bar * 0.5f, Y0), FVector2D(-TW * 0.5f, -22), GEngine->GetSmallFont());
		const FVector2D No = bGlass ? FVector2D(X0 - 24 * LineK, Y0 - 6 * LineK) : FVector2D(W - 25, H - 119); // the north arrow
		Words(TEXT("N"), Ink, FVector2D(No.X, No.Y - 9 * LineK), FVector2D(-5, -22), GEngine->GetMediumFont());
		Fill({No + FVector2D(0, -9) * LineK, No + FVector2D(-6, 5) * LineK, No + FVector2D(6, 5) * LineK}, No, Ink);
	}

}

void ASFTableHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) return;
	const float W = Canvas->SizeX, H = Canvas->SizeY;
	ASFTableController* PC = Cast<ASFTableController>(GetOwningPlayerController());
	ASFBattleManager* B = PC ? PC->Battle() : nullptr;
	if (!Models.IsValid()) { TActorIterator<ASFShipModels> It(GetWorld()); if (It) Models = *It; }
	const bool bStand = PC && PC->bTableView;
	bWorldTable = !bStand && Models.IsValid() && Models->IsDrawingTable();
	if (!bWorldTable && !bStand) DrawRect(Table, 0, 0, W, H); // else the world's backdrop plane is the table, under the 3D ships
	Placed.Reset();
	if (!PC || !B) { DrawText(TEXT("No battle running"), Ink, 40, 40, GEngine->GetLargeFont()); return; }
	{ float MX = 0, MY = 0; if (!PC->GetMousePosition(MX, MY) || !PC->ScreenToPicture(FVector2D(MX, MY), MouseAt)) MouseAt = FVector2D(-1e4, -1e4); }
	const TArray<FSFTableMarker> Markers = B->GetMarkers();
	const FSFTableMarker* Sel = nullptr;
	for (const FSFTableMarker& M : Markers) if (M.Id == PC->SelectedId) Sel = &M;
	// in the table view the marks are already on the glass: only the words are drawn here
	bMarks = !bStand; bWords = true;
	if (bStand) { LineK = ASFTableController::GlassLine; MarkK = ASFTableController::GlassMark; }
	DrawPlot(PC, B, Markers);
	bMarks = true; LineK = MarkK = 1.f;
	// selection box being dragged
	if (PC->bBoxing)
	{
		const FVector2D A0(FMath::Min(PC->BoxStart.X, PC->BoxEnd.X), FMath::Min(PC->BoxStart.Y, PC->BoxEnd.Y)), A1(FMath::Max(PC->BoxStart.X, PC->BoxEnd.X), FMath::Max(PC->BoxStart.Y, PC->BoxEnd.Y));
		DrawRect(A(Own, 0.08f), A0.X, A0.Y, A1.X - A0.X, A1.Y - A0.Y);
		Outline({A0, FVector2D(A1.X, A0.Y), A1, FVector2D(A0.X, A1.Y)}, A(Own, 0.8f), 1.f);
	}

	// top bar: title, rate buttons, clock
	Panel(0, 0, W, 48);
	Buttons.Reset();
	Button(12, 7, 74, 34, TEXT("Menu"), PC->bGameMenu, EButton::GameMenu, 0);
	DrawText(TEXT("Command table"), Ink, 98, 10, GEngine->GetLargeFont(), 0.9f);
	{
		static const float Rates[] = {0.f, 1.f, 10.f, 60.f, 300.f, 600.f, -1.f};
		static const TCHAR* Names[] = {TEXT("Pause"), TEXT("1x"), TEXT("10x"), TEXT("60x"), TEXT("300x"), TEXT("600x"), TEXT("Fit all")};
		float X = 330;
		for (int32 i = 0; i < 7; ++i)
		{
			float TW, TH; GetTextSize(Names[i], TW, TH, GEngine->GetMediumFont(), 0.85f);
			const float BW = FMath::Max(TW + 20, 52.f);
			const bool bOn = Rates[i] >= 0 && FMath::IsNearlyEqual(B->TimeRate, Rates[i]);
			Button(X, 7, BW, 34, Names[i], bOn, Rates[i] >= 0 ? EButton::Rate : EButton::Fit, i, Rates[i]);
			X += BW + 6;
		}
		DrawText(B->GetClockText(), Ink, W - 130, 10, GEngine->GetLargeFont(), 0.9f);
	}
	if (PC->ToastLeft > 0.f)
	{
		TArray<FString> ToastLines; PC->Toast.ParseIntoArrayLines(ToastLines);
		while (ToastLines.Num() > 5) ToastLines.RemoveAt(0);
		const float TH = 12 + 22 * FMath::Max(ToastLines.Num(), 1);
		Panel(16, 56, FMath::Min(W * 0.6f, 900.f), TH);
		for (int32 i = 0; i < ToastLines.Num(); ++i) DrawText(ToastLines[i], Unknown, 26, 62 + i * 22, GEngine->GetSmallFont());
	}

	// selected ship or contact
	if (Sel)
	{
		const float X = W - 370, Y = 60, PW = 350;
		const FLinearColor& Col = Sel->bOwn ? Own : (Sel->TypeCode == TEXT("?") ? Unknown : Foe);
		if (!PC->bPanelOpen)
		{
			// folded away: one strip, so contacts on the right side of the table stay visible
			Panel(X, Y, PW, 40);
			DrawText(Sel->bOwn ? Sel->Label + TEXT("  ") + Sel->SubLabel : Sel->Label, Col, X + 12, Y + 8, GEngine->GetMediumFont(), 0.85f);
			Button(X + PW - 74, Y + 6, 64, 28, TEXT("Show"), false, EButton::Collapse, 0, 0.f, GEngine->GetSmallFont());
		}
		else
		{
		const bool bMulti = Sel->bOwn && PC->SelectedIds.Num() > 1;
		const float CardH = Sel->bOwn ? (bMulti ? 268.f : 242.f) : 138.f;
		Panel(X, Y, PW, CardH);
		Button(X + PW - 74, Y + 8, 64, 28, TEXT("Hide"), false, EButton::Collapse, 0, 0.f, GEngine->GetSmallFont());
		DrawText(Sel->bOwn ? Sel->Label + TEXT("  ") + Sel->SubLabel : Sel->Label, Col, X + 12, Y + 10, GEngine->GetLargeFont(), 0.8f);
		TArray<FString> Lines;
		if (Sel->bOwn)
		{
			Lines.Add(Sel->ClassName + TEXT(" · ") + Sel->UnitLabel);
			Lines.Add(FString::Printf(TEXT("Course %s   Speed %s"), *Pad3(Sel->Heading), *Sel->Speed));
			Lines.Add(FString::Printf(TEXT("Hull %d%%   Shields %d%%"), FMath::RoundToInt(Sel->HullFrac * 100), FMath::RoundToInt(Sel->ShieldFrac * 100)));
			if (Sel->SamsMax > 0) Lines.Add(FString::Printf(TEXT("AA missiles %d of %d"), Sel->SamsLeft, Sel->SamsMax));
			Lines.Add(Sel->GunMaxKm > Sel->GunKm ? FString::Printf(TEXT("Radar %.1f spans   Guns %.1f (max %.1f) spans"), Sel->RadarKm / 10.f, Sel->GunKm / 10.f, Sel->GunMaxKm / 10.f)
			                                     : FString::Printf(TEXT("Radar %.1f spans   Guns %.1f spans"), Sel->RadarKm / 10.f, Sel->GunKm / 10.f));
			Lines.Add(TEXT("Ordered: ") + Sel->Ordered);
			Lines.Add(TEXT("Doing: ") + Sel->Doing);
			if (bMulti)
			{
				TArray<FString> Names;
				for (const FSFTableMarker& M : Markers) if (PC->SelectedIds.Contains(M.Id)) Names.Add(M.Label);
				Lines.Add(FString::Printf(TEXT("%d selected: "), Names.Num()) + FString::Join(Names, TEXT(", ")));
			}
			Lines.Add(bMulti ? TEXT("Orders below and right-click go to all of them.") : TEXT("Right-click: quick course.  Orders below."));
		}
		else
		{
			Lines.Add(Sel->ClassName.IsEmpty() ? FString(TEXT("Unknown contact, not yet identified")) : Sel->ClassName);
			Lines.Add(Sel->bLost ? FString(TEXT("Lost: last known position")) : FString::Printf(TEXT("Tracking, course %s"), *Pad3(Sel->Heading)));
			static const TCHAR* Look[] = {TEXT("Status: no reading yet"), TEXT("Status (rough): "), TEXT("Status (close look): "), TEXT("Status: ")};
			Lines.Add(Sel->StatusLevel > 0 ? Look[FMath::Clamp(Sel->StatusLevel, 0, 3)] + Sel->Status : FString(Look[0]));
		}
		for (int32 i = 0; i < Lines.Num(); ++i)
		{
			const bool bDoingLine = Sel->bOwn && Lines[i].StartsWith(TEXT("Doing: "));
			const FLinearColor C = bDoingLine && Sel->bOffOrders ? Amber : (i == Lines.Num() - 1 && Sel->bOwn ? Dim : Ink);
			DrawText(Lines[i], C, X + 12, Y + 46 + i * 26, GEngine->GetSmallFont());
		}
		if (Sel->bOwn && Sel->Kind == ESFObjKind::Ship) DrawMenu(X, Y + CardH + 10, PW);
		}
	}

	// plot log
	{
		const int32 Total = B->GetLogCount();
		PC->LogSkip = FMath::Clamp(PC->LogSkip, 0, FMath::Max(Total - 1, 0));
		const TArray<FSFLogLine> Log = B->GetLog(8, PC->LogSkip);
		const float LW = FMath::Min(W * 0.55f, 760.f), LH = 26 + 22 * FMath::Max(Log.Num(), 1);
		Panel(16, H - LH - 40, LW, LH);
		LogBox = FBox2D(FVector2D(16, H - LH - 40), FVector2D(16 + LW, H - 40));
		DrawText(PC->LogSkip > 0 ? FString::Printf(TEXT("Plot log  (%d lines back of %d; wheel to scroll)"), PC->LogSkip, Total)
		                         : FString::Printf(TEXT("Plot log  (%d lines; wheel over it to scroll back)"), Total), Dim, 26, H - LH - 34, GEngine->GetSmallFont());
		if (PC->LogSkip > 0) Button(16 + LW - 84, H - LH - 38, 76, 22, TEXT("Latest"), false, EButton::LogLatest, 0, 0.f, GEngine->GetSmallFont());
		for (int32 i = 0; i < Log.Num(); ++i)
			DrawText(Log[i].Clock + TEXT("  ") + Log[i].Text, Log[i].Priority >= 2 ? Ink : Dim, 26, H - LH - 12 + i * 22, GEngine->GetSmallFont());
	}
	Panel(0, H - 32, W, 32);
	DrawText(PC->bHelp ? TEXT("H: hide the key list") : TEXT("Click select   Drag box-select   Right-click course   WASD pan   Wheel zoom   Space pause   V table or plot   H: all keys   Esc menu"),
	         Dim, 16, H - 28, GEngine->GetSmallFont());
	if (PC->bHelp) DrawHelp(W, H);
	if (PC->bGameMenu) DrawGameMenu(W, H);
}

void ASFTableHUD::DrawGameMenu(float W, float H)
{
	ASFTableController* PC = Cast<ASFTableController>(GetOwningPlayerController());
	Buttons.Reset(); // while the menu is open, only its own buttons answer clicks
	if (Canvas && Canvas->Canvas) Canvas->Canvas->Flush_GameThread(true); // table text must not show through the menu
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), 0, 0, W, H);
	const float PW = 360, X = (W - PW) * 0.5f;
	if (PC->bConfirmExit)
	{
		const float PH = 150, Y = (H - PH) * 0.4f;
		Panel(X, Y, PW, PH);
		DrawText(TEXT("Exit to desktop?"), Ink, X + 24, Y + 20, GEngine->GetLargeFont(), 0.8f);
		DrawText(TEXT("The battle is not saved."), Dim, X + 24, Y + 56, GEngine->GetSmallFont());
		Button(X + 24, Y + 92, 150, 36, TEXT("Exit"), false, EButton::MenuAction, int32(ASFTableController::EMenu::ExitYes));
		Button(X + PW - 174, Y + 92, 150, 36, TEXT("Cancel"), false, EButton::MenuAction, int32(ASFTableController::EMenu::ExitNo));
		return;
	}
	struct FEntry { const TCHAR* Label; ASFTableController::EMenu Action; bool bLater; };
	static const FEntry Entries[] = {
		{TEXT("Resume"), ASFTableController::EMenu::Resume, false},
		{TEXT("Restart battle"), ASFTableController::EMenu::Restart, false},
		{TEXT("Save battle"), ASFTableController::EMenu::Save, true},
		{TEXT("Load battle"), ASFTableController::EMenu::Load, true},
		{TEXT("Screenshot"), ASFTableController::EMenu::Screenshot, false},
		{TEXT("Settings"), ASFTableController::EMenu::Settings, true},
		{TEXT("Exit to desktop"), ASFTableController::EMenu::Exit, false},
	};
	const int32 N = UE_ARRAY_COUNT(Entries);
	const float PH = 70 + N * 46 + (PC->MenuNote.IsEmpty() ? 0 : 34), Y = (H - PH) * 0.4f;
	Panel(X, Y, PW, PH);
	DrawText(TEXT("Paused"), Ink, X + 24, Y + 16, GEngine->GetLargeFont(), 0.8f);
	float RY = Y + 58;
	for (int32 i = 0; i < N; ++i)
	{
		Button(X + 24, RY, PW - 48, 38, Entries[i].Label, false, EButton::MenuAction, int32(Entries[i].Action));
		if (Entries[i].bLater) DrawText(TEXT("coming later"), Dim, X + PW - 128, RY + 12, GEngine->GetSmallFont());
		RY += 46;
	}
	if (!PC->MenuNote.IsEmpty()) DrawText(PC->MenuNote, Unknown, X + 24, RY + 6, GEngine->GetSmallFont());
}

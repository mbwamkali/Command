#include "SFTableEffects.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "RenderUtils.h"
#include "EngineUtils.h"
#include "SFBattleManager.h"
#include "SFShipModels.h"
#include "SFShipRecipes.h"

namespace
{
	const FLinearColor OwnFire = FLinearColor(1.f, 0.92f, 0.6f);
	const FLinearColor FoeFire = FLinearColor(1.f, 0.5f, 0.3f);
	const FLinearColor ShieldC = FLinearColor(0.75f, 0.9f, 1.f);
	const FLinearColor FireC = FLinearColor(1.f, 0.55f, 0.15f);
	const FLinearColor Smoke = FLinearColor(0.42f, 0.44f, 0.43f);

	float GScale = 1.f; // this draw's line and spark scale

	float Hash(uint32 X) { X ^= X >> 16; X *= 0x7feb352dU; X ^= X >> 15; X *= 0x846ca68bU; X ^= X >> 16; return float(X & 0xffffff) / float(0xffffff); }

	// a soft round glow: bright centre fading to nothing at radius R. Additive (light) or translucent (smoke).
	void Glow(UCanvas* C, const FVector2D& P, float R, const FLinearColor& Col, float Alpha, bool bAdd = true)
	{
		if (R < 0.5f || Alpha <= 0.01f) return;
		const int32 N = R > 30 ? 24 : 14;
		TArray<FCanvasUVTri> Tris; Tris.Reserve(N);
		const FLinearColor In = bAdd ? FLinearColor(Col.R * Alpha, Col.G * Alpha, Col.B * Alpha, 1.f) : Col.CopyWithNewOpacity(Alpha);
		const FLinearColor Out = bAdd ? FLinearColor(0, 0, 0, 1.f) : Col.CopyWithNewOpacity(0.f);
		for (int32 i = 0; i < N; ++i)
		{
			const float A0 = 2 * PI * i / N, A1 = 2 * PI * (i + 1) / N;
			FCanvasUVTri T;
			T.V0_Pos = P; T.V1_Pos = P + FVector2D(FMath::Cos(A0), FMath::Sin(A0)) * R; T.V2_Pos = P + FVector2D(FMath::Cos(A1), FMath::Sin(A1)) * R;
			T.V0_Color = In; T.V1_Color = T.V2_Color = Out;
			Tris.Add(T);
		}
		FCanvasTriangleItem Item(Tris, GWhiteTexture);
		Item.BlendMode = bAdd ? SE_BLEND_Additive : SE_BLEND_Translucent;
		C->DrawItem(Item);
	}
	// a ring of light, for shield ripples
	void Halo(UCanvas* C, const FVector2D& P, float R, float Width, const FLinearColor& Col, float Alpha)
	{
		if (R < 1.f || Alpha <= 0.01f) return;
		const int32 N = 40;
		TArray<FCanvasUVTri> Tris;
		const FLinearColor Mid(Col.R * Alpha, Col.G * Alpha, Col.B * Alpha, 1.f), Zero(0, 0, 0, 1.f);
		for (int32 i = 0; i < N; ++i)
		{
			const float A0 = 2 * PI * i / N, A1 = 2 * PI * (i + 1) / N;
			const FVector2D D0(FMath::Cos(A0), FMath::Sin(A0)), D1(FMath::Cos(A1), FMath::Sin(A1));
			for (int32 Side = 0; Side < 2; ++Side)
			{
				const float Ro = Side ? R + Width : FMath::Max(0.f, R - Width);
				FCanvasUVTri T;
				T.V0_Pos = P + D0 * R; T.V1_Pos = P + D1 * R; T.V2_Pos = P + D0 * Ro; T.V0_Color = T.V1_Color = Mid; T.V2_Color = Zero; Tris.Add(T);
				T.V0_Pos = P + D1 * R; T.V1_Pos = P + D1 * Ro; T.V2_Pos = P + D0 * Ro; T.V0_Color = Mid; T.V1_Color = T.V2_Color = Zero; Tris.Add(T);
			}
		}
		FCanvasTriangleItem Item(Tris, GWhiteTexture);
		Item.BlendMode = SE_BLEND_Additive;
		C->DrawItem(Item);
	}
	// a streak of light from A (dim tail) to B (bright head)
	void Streak(UCanvas* C, const FVector2D& A, const FVector2D& B, float Width, const FLinearColor& Col, float Alpha)
	{
		const FVector2D D = B - A; const double L = D.Size(); if (L < 0.5) return;
		const FVector2D N = FVector2D(-D.Y, D.X) / L * Width * GScale * 0.5f;
		const FLinearColor Head(Col.R * Alpha, Col.G * Alpha, Col.B * Alpha, 1.f), Tail(0, 0, 0, 1.f);
		TArray<FCanvasUVTri> Tris;
		FCanvasUVTri T;
		T.V0_Pos = A; T.V1_Pos = B + N; T.V2_Pos = B - N; T.V0_Color = Tail; T.V1_Color = T.V2_Color = Head; Tris.Add(T);
		FCanvasTriangleItem Item(Tris, GWhiteTexture);
		Item.BlendMode = SE_BLEND_Additive;
		C->DrawItem(Item);
	}
	FVector2D Fwd2(float HeadingDeg) { const float R = FMath::DegreesToRadians(HeadingDeg); return FVector2D(FMath::Sin(R), -FMath::Cos(R)); } // screen
	float SpeedLevel(const FString& S) { return S == TEXT("flank") ? 1.f : S == TEXT("cruise") ? 0.6f : S == TEXT("quiet") ? 0.25f : 0.f; }
}

void FSFTableEffects::Update(const ASFBattleManager& B, const TArray<FSFTableMarker>& Markers, double Now)
{
	TArray<FSFHit> Hits; TArray<FSFFlak> Flak; float SimTime = 0.f;
	B.GetWeaponsFire(Shots, Hits, Flak, SimTime);
	for (TActorIterator<ASFShipModels> It(B.GetWorld()); It; ++It) It->MoveCoastShots(Shots);
	const bool bNewStep = SimTime != LastSimTime;
	{
		TArray<FSFShot> NewCiws;
		B.GetAirDefence(Missiles, NewCiws);
		if (bNewStep) { Ciws = MoveTemp(NewCiws); CiwsAt = Now; }
	}
	LastSimTime = SimTime;
	auto Add = [&](EBurst K, const FVector& At, int32 Ship, bool bOwnFire, float Life, uint32 Seed)
	{
		// several hits on one ship in one step make one bigger burst, not a pile of glows that adds up to white
		if (Ship >= 0 && K != EBurst::Flak && K != EBurst::Launch)
			for (FBurst& B0 : Bursts)
				if (B0.Start == Now && B0.ShipId == Ship && B0.Kind == K) { ++B0.Count; return; }
		Bursts.Add({K, At, Ship, bOwnFire, Now, Life, Seed, 1});
	};
	if (bNewStep && bPrimed)
	{
		for (const FSFHit& H : Hits)
		{
			const FSFTableMarker* T = H.ShipId >= 0 ? Markers.FindByPredicate([&](const FSFTableMarker& M) { return M.Id == H.ShipId; }) : nullptr;
			const float Sh = T ? (T->bOwn ? T->ShieldFrac : T->ShieldEst) : -1.f;
			EBurst K = !T ? EBurst::Miss : H.Type == ESFHitType::Torpedo ? EBurst::Torpedo : Sh > 0.05f ? EBurst::Shield : EBurst::Hull;
			if (K == EBurst::Torpedo && Sh > 0.05f) Add(EBurst::Shield, H.Location, H.ShipId, H.bOwnFire, 1.0f, uint32(Now * 977) + H.ShipId);
			Add(K, H.Location, H.ShipId, H.bOwnFire, K == EBurst::Torpedo ? 1.4f : K == EBurst::Shield ? 0.8f : 0.6f, uint32(Bursts.Num() * 7919 + H.ShipId));
		}
		for (const FSFFlak& F : Flak) Add(EBurst::Flak, F.Location, F.SquadronId, F.bOwnFire, 0.9f, uint32(Bursts.Num() * 104729 + F.SquadronId));
		// shells that have only just left their guns: one muzzle flash per firing ship (a salvo's shells share a spot)
		TArray<FVector> Flashed;
		for (const FSFShot& S : Shots)
		{
			const double All = FVector::Dist2D(S.Origin, S.Aim), Gone = FVector::Dist2D(S.Origin, S.Location);
			if (All <= 0 || Gone / All >= 0.06) continue;
			if (Flashed.ContainsByPredicate([&](const FVector& F) { return FVector::Dist2D(F, S.Origin) < 30.0; })) continue; // within 300 m
			Flashed.Add(S.Origin);
			Add(EBurst::Muzzle, S.Origin, -1, S.bOwn, 0.3f, uint32(Gone * 13));
		}
	}
	// torpedoes: a flare when one first shows up, and a trail behind each
	TSet<int32> Now_;
	for (const FSFTableMarker& M : Markers)
	{
		if (M.Kind != ESFObjKind::Torpedo) continue;
		Now_.Add(M.Id);
		if (!SeenTorps.Contains(M.Id)) { SeenTorps.Add(M.Id); if (bPrimed) Add(EBurst::Launch, M.Location, M.Id, M.bOwn, 0.7f, uint32(M.Id)); }
		TArray<FVector>& T = Trails.FindOrAdd(M.Id);
		if (T.Num() == 0 || FVector::Dist2D(T.Last(), M.Location) > 2.0) { T.Add(M.Location); if (T.Num() > 24) T.RemoveAt(0); }
	}
	for (auto It = Trails.CreateIterator(); It; ++It) if (!Now_.Contains(It.Key())) It.RemoveCurrent();
	SeenTorps = SeenTorps.Intersect(Now_);
	Bursts.RemoveAll([&](const FBurst& X) { return Now - X.Start > X.Life; });
	if (Bursts.Num() > 600) Bursts.RemoveAt(0, Bursts.Num() - 600);
	bPrimed = true;
}

void FSFTableEffects::Draw(UCanvas* C, const FSFTableMap& Map, double PxPerKm, const TArray<FSFTableMarker>& Markers, const TArray<FSFWreck>& Wrecks, double Now, bool bModels, float Scale)
{
	if (!C) return;
	GScale = Scale;
	const float W = Map.W, H = Map.H;
	auto Visible = [&](const FVector2D& P, float M) { return P.X > -M && P.Y > -M && P.X < W + M && P.Y < H + M; };
	const float Flick = 0.85f + 0.15f * FMath::Sin(float(Now) * 31.f);

	// ships: engine glow by speed, smoke and fire when hurt
	for (const FSFTableMarker& M : Markers)
	{
		if (M.Kind != ESFObjKind::Ship || M.bLost || M.TypeCode == TEXT("?")) continue;
		const FVector2D P = Map.ToScreen(M.Location);
		const float LenPx = float(M.LengthKm * PxPerKm);
		if (LenPx < 12.f || !Visible(P, LenPx)) continue;
		FVector2D F = Fwd2(M.Heading), S(-F.Y, F.X); // S: starboard on screen
		F.Y *= Map.Tilt; S.Y *= Map.Tilt;            // lying on the tilted table
		const float Sp = SpeedLevel(M.Speed);
		if (Sp > 0.f)
		{
			const FLinearColor Eng = M.bOwn ? FLinearColor(0.45f, 0.8f, 1.f) : FLinearColor(1.f, 0.5f, 0.3f);
			// small on screen: the engines merge, so one dim glow; up close each bell glows with its plume
			const TArray<FVector> Pts = SFShips::EnginePoints(M.TypeCode, bModels);   // the model's own nozzles when it is shown
			const float Near = FMath::Clamp((LenPx - 12.f) / 80.f, 0.f, 1.f);
			for (int32 e = 0; e < Pts.Num(); ++e)
			{
				if (Near < 0.3f && e > 0) break;
				const FVector& E = Pts[e];
				const FVector2D Q = P + F * (E.X * LenPx) + S * (Near < 0.3f ? 0.f : E.Y * LenPx);
				const float R = FMath::Max(1.5f, LenPx * 0.045f);
				const float Al = (0.25f + 0.65f * Near) * Flick / FMath::Sqrt(float(Near < 0.3f ? 1 : Pts.Num()));
				Glow(C, Q, R * (1.2f + Sp), Eng, Al);
				Streak(C, Q - F * (R * (2.f + 7.f * Sp)), Q, R * 1.3f, Eng, 0.55f * Sp * Al);
			}
		}
		const float Hull = M.bOwn ? M.HullFrac : (M.StatusLevel > 0 ? M.HullEst : -1.f);
		if (Hull >= 0.f && Hull < 0.6f && LenPx > 25.f)
		{
			// smoke drifting off the damage, thicker the worse it is; fires below a third
			const float Hurt = (0.6f - Hull) / 0.6f;
			const uint32 Seed = uint32(M.Id) * 2654435761u;
			for (int32 i = 0; i < 6; ++i)
			{
				const float Ph = FMath::Fmod(float(Now) * 0.35f + Hash(Seed + i), 1.f);
				const FVector2D Src = P + F * ((Hash(Seed + 31 * i) - 0.55f) * LenPx * 0.6f) + S * ((Hash(Seed + 57 * i) - 0.5f) * LenPx * 0.15f);
				const FVector2D Q = Src - F * (Ph * LenPx * 0.5f) + FVector2D(0.3f, -0.5f) * (Ph * LenPx * 0.25f);
				Glow(C, Q, LenPx * (0.05f + 0.12f * Ph) * (0.6f + Hurt), Smoke, (1.f - Ph) * 0.55f * (0.4f + Hurt), false);
				if (Hull < 0.34f && i < 3) Glow(C, Src, LenPx * 0.035f * (0.8f + 0.4f * Hash(Seed + i + uint32(Now * 12))), FireC, 0.9f);
			}
		}
	}
	// fresh wrecks burn out
	for (const FSFWreck& K : Wrecks)
	{
		if (K.AgeSeconds > 240.f) continue;
		const FVector2D P = Map.ToScreen(K.Location);
		const float LenPx = float(SFShips::LengthKm(K.TypeCode) * PxPerKm);
		if (LenPx < 12.f || !Visible(P, LenPx)) continue;
		const float Life = 1.f - K.AgeSeconds / 240.f;
		const uint32 Seed = uint32(K.Id) * 40503u;
		for (int32 i = 0; i < 4; ++i)
		{
			const FVector2D Q = P + Fwd2(K.Heading) * ((Hash(Seed + i) - 0.5f) * LenPx * 0.7f);
			Glow(C, Q, LenPx * 0.06f * (0.7f + 0.5f * Hash(Seed + i + uint32(Now * 9))), FireC, 0.8f * Life);
			const float Ph = FMath::Fmod(float(Now) * 0.25f + Hash(Seed + 9 * i), 1.f);
			Glow(C, Q + FVector2D(0.4f, -0.6f) * (Ph * LenPx * 0.4f), LenPx * (0.08f + 0.15f * Ph), Smoke, (1.f - Ph) * 0.5f * Life, false);
		}
	}
	// torpedo trails
	for (const TPair<int32, TArray<FVector>>& T : Trails)
	{
		const FSFTableMarker* M = Markers.FindByPredicate([&](const FSFTableMarker& X) { return X.Id == T.Key; });
		const FLinearColor Col = M && M->bOwn ? FLinearColor(0.55f, 0.85f, 1.f) : FLinearColor(1.f, 0.6f, 0.4f);
		for (int32 i = 1; i < T.Value.Num(); ++i)
		{
			const FVector2D A = Map.ToScreen(T.Value[i - 1]), B = Map.ToScreen(T.Value[i]);
			if (!Visible(B, 50)) continue;
			Streak(C, A, B, 2.f, Col, 0.5f * float(i) / T.Value.Num());
		}
		if (M) Glow(C, Map.ToScreen(M->Location), 5.f * GScale, Col, 0.8f * Flick);
	}
	// shells in flight: a bright head and a short tail toward the gun
	for (const FSFShot& S : Shots)
	{
		const FVector2D P = Map.ToScreen(S.Location), O = Map.ToScreen(S.Origin);
		if (!Visible(P, 20)) continue;
		const FVector2D D = (P - O).GetSafeNormal();
		const float Tail = FMath::Clamp(float(FVector2D::Distance(P, O)), 0.f, 26.f * GScale);
		const FLinearColor& Col = S.bOwn ? OwnFire : FoeFire;
		Streak(C, P - D * Tail, P, 2.f, Col, 0.7f);
		Glow(C, P, 2.5f * GScale, Col, 0.6f);
	}
	// AA missiles: a pale smoke trail back toward the launcher (a few km at most) and a hot head
	for (const FSFShot& S : Missiles)
	{
		const FVector2D P = Map.ToScreen(S.Location), O = Map.ToScreen(S.Origin);
		if (!Visible(P, 60)) continue;
		const FVector2D D = (P - O).GetSafeNormal();
		const float Tail = FMath::Min(float(FVector2D::Distance(P, O)), FMath::Max(18.f * GScale, float(5.0 * PxPerKm)));
		const FLinearColor Trail = S.bOwn ? FLinearColor(0.75f, 0.9f, 1.f) : FLinearColor(1.f, 0.8f, 0.7f);
		Streak(C, P - D * Tail, P - D * (Tail * 0.4f), 1.5f, Trail, 0.18f);
		Streak(C, P - D * (Tail * 0.4f), P, 2.f, Trail, 0.45f);
		Glow(C, P, 3.5f * GScale, FLinearColor(1.f, 0.95f, 0.75f), 0.9f * Flick);
	}
	// close-in mounts: short bright bursts of fire from the ship at the torpedo, shown for a moment each step
	if (CiwsAt >= 0.0 && Now - CiwsAt < 0.35)
	{
		const float Fade = 1.f - float((Now - CiwsAt) / 0.35);
		for (const FSFShot& S : Ciws)
		{
			const FVector2D P = Map.ToScreen(S.Location), O = Map.ToScreen(S.Origin);
			if (!Visible(P, 40) && !Visible(O, 40)) continue;
			const FLinearColor& Col = S.bOwn ? OwnFire : FoeFire;
			const FVector2D D = P - O;
			for (int32 k = 0; k < 4; ++k)   // a dashed stream of rounds
			{
				const float A = (float(k) + FMath::Fmod(float(Now) * 9.f, 1.f)) / 4.f, B2 = FMath::Min(1.f, A + 0.12f);
				Streak(C, O + D * A, O + D * B2, 1.5f, Col, 0.8f * Fade);
			}
			Glow(C, P, 4.f * GScale, FLinearColor(1.f, 0.85f, 0.5f), 0.7f * Fade * Flick);
		}
	}
	// bursts
	for (const FBurst& X : Bursts)
	{
		const float T = float((Now - X.Start) / X.Life); if (T < 0.f || T > 1.f) continue;
		FVector2D P = Map.ToScreen(X.At);
		const FSFTableMarker* Ship = X.ShipId >= 0 && X.Kind != EBurst::Flak ? Markers.FindByPredicate([&](const FSFTableMarker& M) { return M.Id == X.ShipId; }) : nullptr;
		const float LenPx = Ship ? FMath::Max(14.f * GScale, float(Ship->LengthKm * PxPerKm)) : 14.f * GScale;
		if (!Visible(P, LenPx * 1.5f)) continue;
		const float Fade = 1.f - T;
		const float Many = FMath::Sqrt(float(FMath::Min(X.Count, 9))); // 1 .. 3
		switch (X.Kind)
		{
		case EBurst::Shield:
			// the shield lights up around the ship and a ripple runs out from where it was hit
			if (Ship) { const FVector2D SP = Map.ToScreen(Ship->Location); Halo(C, SP, LenPx * (0.6f + 0.15f * T), LenPx * 0.08f + 2.f, ShieldC, FMath::Min(1.f, 0.5f + 0.15f * Many) * Fade * Fade); }
			Glow(C, P, (5.f * GScale + LenPx * 0.1f) * (0.6f + T) * Many, ShieldC, 0.45f * Fade);
			break;
		case EBurst::Hull:
			Glow(C, P, (5.f * GScale + LenPx * 0.1f) * (0.5f + T) * Many, FireC, 0.7f * Fade);
			for (int32 i = 0; i < 4 + X.Count; ++i)
			{
				const float A = 2 * PI * Hash(X.Seed + i), D = (8.f * GScale + LenPx * 0.2f) * T * (0.5f + Hash(X.Seed + 7 * i));
				const FVector2D Q = P + FVector2D(FMath::Cos(A), FMath::Sin(A)) * D;
				Streak(C, P + (Q - P) * 0.6f, Q, 1.6f, FireC, Fade);
			}
			break;
		case EBurst::Torpedo:
			Glow(C, P, (10.f * GScale + LenPx * 0.3f) * (0.4f + T) * Many, FLinearColor(1.f, 0.85f, 0.6f), 0.8f * Fade);
			Glow(C, P, (6.f * GScale + LenPx * 0.2f) * (0.8f + T) * Many, FireC, 0.7f * Fade);
			break;
		case EBurst::Miss:
			Glow(C, P, (4.f + 5.f * T) * GScale, X.bOwnFire ? OwnFire : FoeFire, 0.5f * Fade);
			break;
		case EBurst::Muzzle:
			Glow(C, P, 4.f * GScale + FMath::Clamp(float(PxPerKm * 0.06), 0.f, 18.f), X.bOwnFire ? OwnFire : FoeFire, 0.75f * Fade * Fade);
			break;
		case EBurst::Launch:
			Glow(C, P, (7.f + 6.f * T) * GScale, X.bOwnFire ? FLinearColor(0.6f, 0.9f, 1.f) : FLinearColor(1.f, 0.65f, 0.45f), Fade);
			break;
		case EBurst::Flak:
			// a few puffs around the squadron, each a quick flash then a dark smudge
			for (int32 i = 0; i < 3; ++i)
			{
				const float A = 2 * PI * Hash(X.Seed + 3 * i), D = (6.f * GScale + float(PxPerKm) * 0.8f) * Hash(X.Seed + 11 * i);
				const float Dl = 0.25f * i, Ti = FMath::Clamp((T - Dl) / (1.f - Dl), 0.f, 1.f);
				if (Ti <= 0.f) continue;
				const FVector2D Q = P + FVector2D(FMath::Cos(A), FMath::Sin(A)) * FMath::Min(D, 40.f * GScale);
				if (Ti < 0.3f) Glow(C, Q, (3.f + 4.f * Ti) * GScale, X.bOwnFire ? OwnFire : FoeFire, 1.f - Ti / 0.3f);
				Glow(C, Q, (3.f + 5.f * Ti) * GScale, Smoke * 0.6f, 0.55f * (1.f - Ti), false);
			}
			break;
		}
	}
}

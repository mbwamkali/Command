#include "SFShipRecipes.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	using S = ESFPartShape;
	using R = ESFPartRole;
	FSFShipPart P(S Shape, R Role, FVector Pos, FVector Size, bool bAlongX = true, bool bBack = false)
	{
		FSFShipPart Out; Out.Shape = Shape; Out.Role = Role; Out.Pos = Pos; Out.Size = Size; Out.bAlongX = bAlongX; Out.bBack = bBack;
		return Out;
	}
	// a pointed hull: a box body and a cone bow, beam B and depth D (in lengths), body from the stern to Front
	void Hull(TArray<FSFShipPart>& O, float B, float D, float Front = 0.3f)
	{
		const float Body = 0.5f + Front;
		O.Add(P(S::Box, R::Hull, FVector(-0.5f + Body * 0.5f, 0, 0), FVector(Body, B, D)));
		O.Add(P(S::Cone, R::Hull, FVector(Front + (0.5f - Front) * 0.5f, 0, 0), FVector(0.5f - Front, B, D)));
	}
	// N engine bells across the stern, each of radius Rd
	void Engines(TArray<FSFShipPart>& O, int32 N, float Rd, float Spread, float Z = 0.f)
	{
		for (int32 i = 0; i < N; ++i)
		{
			const float Y = N == 1 ? 0.f : -Spread + 2.f * Spread * i / (N - 1);
			O.Add(P(S::Cylinder, R::Frame, FVector(-0.47f, Y, Z), FVector(0.06f, Rd * 2.2f, Rd * 2.2f)));
			O.Add(P(S::Cylinder, R::Engine, FVector(-0.505f, Y, Z), FVector(0.012f, Rd * 1.8f, Rd * 1.8f)));
		}
	}
	// a gun turret on the deck at X: a squat armoured drum and Barrels barrels pointing to the bow (or stern)
	void Turret(TArray<FSFShipPart>& O, float X, float Rd, float DeckZ, int32 Barrels = 2, bool bAft = false)
	{
		O.Add(P(S::Cylinder, R::Armor, FVector(X, 0, DeckZ + Rd * 0.35f), FVector(Rd * 2, Rd * 2, Rd * 0.7f), false));
		const float Dir = bAft ? -1.f : 1.f;
		for (int32 i = 0; i < Barrels; ++i)
		{
			const float Y = Barrels == 1 ? 0.f : (i - (Barrels - 1) * 0.5f) * Rd * 0.6f;
			O.Add(P(S::Cylinder, R::Frame, FVector(X + Dir * Rd * 1.6f, Y, DeckZ + Rd * 0.4f), FVector(Rd * 2.0f, Rd * 0.22f, Rd * 0.22f)));
		}
	}
	// bridge tower with a glass band
	void Bridge(TArray<FSFShipPart>& O, float X, float Y, float DeckZ, FVector Size)
	{
		O.Add(P(S::Box, R::Armor, FVector(X, Y, DeckZ + Size.Z * 0.5f), Size));
		O.Add(P(S::Box, R::Glass, FVector(X + Size.X * 0.45f, Y, DeckZ + Size.Z * 0.78f), FVector(Size.X * 0.14f, Size.Y * 1.02f, Size.Z * 0.18f)));
	}
	void Emitter(TArray<FSFShipPart>& O, FVector At, float Rd) { O.Add(P(S::Ball, R::Emitter, At, FVector(Rd * 2, Rd * 2, Rd * 2))); }

	TMap<FString, TArray<FSFShipPart>> Build()
	{
		TMap<FString, TArray<FSFShipPart>> M;
		{	// battleship: broad armoured hull, spinal lance down the middle, three turrets, big drive
			TArray<FSFShipPart>& O = M.Add(TEXT("BB"));
			Hull(O, 0.26f, 0.17f, 0.28f);
			O.Add(P(S::Box, R::Armor, FVector(-0.05f, 0.135f, 0), FVector(0.6f, 0.02f, 0.13f)));   // belt armour
			O.Add(P(S::Box, R::Armor, FVector(-0.05f, -0.135f, 0), FVector(0.6f, 0.02f, 0.13f)));
			O.Add(P(S::Cylinder, R::Emitter, FVector(0.47f, 0, 0.0f), FVector(0.08f, 0.035f, 0.035f)));   // lance muzzle
			O.Add(P(S::Box, R::Deck, FVector(-0.06f, 0, 0.095f), FVector(0.66f, 0.2f, 0.02f)));
			Turret(O, 0.25f, 0.05f, 0.105f, 3); Turret(O, 0.1f, 0.05f, 0.105f, 3); Turret(O, -0.36f, 0.05f, 0.105f, 3, true);
			Bridge(O, -0.1f, 0, 0.105f, FVector(0.12f, 0.09f, 0.09f));
			Emitter(O, FVector(-0.22f, 0.08f, 0.12f), 0.018f); Emitter(O, FVector(-0.22f, -0.08f, 0.12f), 0.018f);
			Engines(O, 3, 0.045f, 0.08f);
		}
		{	// fleet carrier: long flight deck overhanging the hull, island to starboard
			TArray<FSFShipPart>& O = M.Add(TEXT("CV"));
			Hull(O, 0.2f, 0.13f, 0.32f);
			O.Add(P(S::Box, R::Deck, FVector(0.0f, 0, 0.08f), FVector(0.92f, 0.3f, 0.025f)));
			O.Add(P(S::Box, R::Frame, FVector(0.0f, 0, 0.094f), FVector(0.86f, 0.012f, 0.004f)));   // centre line
			O.Add(P(S::Box, R::Frame, FVector(0.42f, 0, 0.04f), FVector(0.05f, 0.18f, 0.06f)));     // bow bay opening
			Bridge(O, -0.05f, 0.125f, 0.092f, FVector(0.14f, 0.04f, 0.08f));
			Emitter(O, FVector(-0.3f, -0.12f, 0.1f), 0.014f);
			Engines(O, 2, 0.045f, 0.06f);
		}
		{	// light carrier: the same idea, shorter and slimmer
			TArray<FSFShipPart>& O = M.Add(TEXT("CVL"));
			Hull(O, 0.18f, 0.12f, 0.3f);
			O.Add(P(S::Box, R::Deck, FVector(0.02f, 0, 0.075f), FVector(0.86f, 0.25f, 0.022f)));
			O.Add(P(S::Box, R::Frame, FVector(0.02f, 0, 0.087f), FVector(0.8f, 0.012f, 0.004f)));
			Bridge(O, -0.08f, 0.105f, 0.086f, FVector(0.12f, 0.035f, 0.07f));
			Engines(O, 2, 0.04f, 0.05f);
		}
		{	// heavy cruiser: two turrets, tower amidships
			TArray<FSFShipPart>& O = M.Add(TEXT("CA"));
			Hull(O, 0.18f, 0.13f, 0.25f);
			O.Add(P(S::Box, R::Deck, FVector(-0.05f, 0, 0.073f), FVector(0.62f, 0.14f, 0.016f)));
			Turret(O, 0.2f, 0.045f, 0.08f, 3); Turret(O, -0.32f, 0.045f, 0.08f, 3, true);
			Bridge(O, -0.04f, 0, 0.08f, FVector(0.13f, 0.07f, 0.08f));
			Emitter(O, FVector(-0.18f, 0, 0.1f), 0.016f);
			Engines(O, 2, 0.04f, 0.05f);
		}
		{	// AA cruiser, the turtle: a domed hex carapace with a gun ridge, white-hot emitters on the rim
			TArray<FSFShipPart>& O = M.Add(TEXT("CLAA"));
			Hull(O, 0.2f, 0.11f, 0.28f);
			O.Add(P(S::Ball, R::Armor, FVector(-0.04f, 0, 0.04f), FVector(0.78f, 0.34f, 0.16f)));
			O.Add(P(S::Box, R::Armor, FVector(-0.04f, 0, 0.12f), FVector(0.5f, 0.05f, 0.03f)));   // gun ridge
			for (float X : {0.15f, 0.0f, -0.15f, -0.3f}) O.Add(P(S::Cylinder, R::Frame, FVector(X, 0, 0.14f), FVector(0.04f, 0.04f, 0.02f), false));
			for (float X : {0.2f, -0.05f, -0.3f}) { Emitter(O, FVector(X, 0.16f, 0.03f), 0.014f); Emitter(O, FVector(X, -0.16f, 0.03f), 0.014f); }
			Engines(O, 2, 0.035f, 0.05f);
		}
		{	// destroyer: slim and fast, a turret each end, torpedo tubes amidships
			TArray<FSFShipPart>& O = M.Add(TEXT("DD"));
			Hull(O, 0.13f, 0.1f, 0.22f);
			O.Add(P(S::Box, R::Deck, FVector(-0.05f, 0, 0.055f), FVector(0.6f, 0.1f, 0.012f)));
			Turret(O, 0.15f, 0.035f, 0.06f, 2); Turret(O, -0.36f, 0.035f, 0.06f, 2, true);
			Bridge(O, 0.02f, 0, 0.06f, FVector(0.1f, 0.06f, 0.06f));
			O.Add(P(S::Cylinder, R::Frame, FVector(-0.14f, 0.04f, 0.07f), FVector(0.16f, 0.025f, 0.025f)));   // torpedo tubes
			O.Add(P(S::Cylinder, R::Frame, FVector(-0.14f, -0.04f, 0.07f), FVector(0.16f, 0.025f, 0.025f)));
			Engines(O, 2, 0.03f, 0.035f);
		}
		{	// EW destroyer: a destroyer with a big dish and masts in place of the forward guns
			TArray<FSFShipPart>& O = M.Add(TEXT("DDE"));
			Hull(O, 0.13f, 0.1f, 0.22f);
			O.Add(P(S::Box, R::Deck, FVector(-0.05f, 0, 0.055f), FVector(0.6f, 0.1f, 0.012f)));
			O.Add(P(S::Cylinder, R::Emitter, FVector(0.14f, 0, 0.1f), FVector(0.12f, 0.12f, 0.012f), false));   // dish
			O.Add(P(S::Cylinder, R::Frame, FVector(0.14f, 0, 0.08f), FVector(0.015f, 0.015f, 0.04f), false));
			Bridge(O, 0.0f, 0, 0.06f, FVector(0.1f, 0.06f, 0.06f));
			O.Add(P(S::Box, R::Frame, FVector(-0.12f, 0, 0.11f), FVector(0.01f, 0.01f, 0.1f)));   // mast
			Turret(O, -0.36f, 0.035f, 0.06f, 2, true);
			Engines(O, 2, 0.03f, 0.035f);
		}
		{	// destroyer escort, the umbrella: a petal shield dish ahead of the bow, so it can run straight at a threat
			TArray<FSFShipPart>& O = M.Add(TEXT("DE"));
			Hull(O, 0.15f, 0.11f, 0.2f);
			O.Add(P(S::Cylinder, R::Armor, FVector(0.47f, 0, 0.0f), FVector(0.035f, 0.42f, 0.32f)));   // dish facing forward
			O.Add(P(S::Cylinder, R::Emitter, FVector(0.495f, 0, 0.0f), FVector(0.01f, 0.08f, 0.08f)));
			O.Add(P(S::Box, R::Frame, FVector(0.4f, 0, 0.0f), FVector(0.12f, 0.03f, 0.03f)));          // dish arm
			Turret(O, -0.05f, 0.035f, 0.06f, 2); Turret(O, -0.3f, 0.035f, 0.06f, 2, true);
			Bridge(O, 0.12f, 0, 0.055f, FVector(0.1f, 0.07f, 0.06f));
			Engines(O, 2, 0.035f, 0.04f);
		}
		{	// frigate: small hull, one turret
			TArray<FSFShipPart>& O = M.Add(TEXT("FF"));
			Hull(O, 0.16f, 0.12f, 0.2f);
			Turret(O, 0.12f, 0.045f, 0.06f, 2);
			Bridge(O, -0.08f, 0, 0.06f, FVector(0.13f, 0.08f, 0.07f));
			Engines(O, 1, 0.05f, 0.f);
		}
		{	// Shade hunter and killer: smooth cigar hulls with fins and a long drive
			auto Shade = [&](const TCHAR* Code, float B, bool bSpine, bool bArtillery)
			{
				TArray<FSFShipPart>& O = M.Add(Code);
				O.Add(P(S::Cylinder, R::Hull, FVector(-0.05f, 0, 0), FVector(0.6f, B, B * 0.8f)));
				O.Add(P(S::Cone, R::Hull, FVector(0.375f, 0, 0), FVector(0.25f, B, B * 0.8f)));
				O.Add(P(S::Cone, R::Hull, FVector(-0.43f, 0, 0), FVector(0.14f, B * 0.9f, B * 0.7f), true, true));
				O.Add(P(S::Box, R::Armor, FVector(-0.25f, 0, 0), FVector(0.2f, B * 2.4f, 0.01f)));          // fins
				O.Add(P(S::Box, R::Armor, FVector(-0.25f, 0, B * 0.5f), FVector(0.18f, 0.01f, B * 0.8f)));
				O.Add(P(S::Box, R::Glass, FVector(0.25f, 0, B * 0.36f), FVector(0.1f, B * 0.4f, 0.01f)));
				if (bSpine) O.Add(P(S::Box, R::Armor, FVector(0.0f, 0, B * 0.42f), FVector(0.4f, B * 0.25f, 0.03f)));
				if (bArtillery) O.Add(P(S::Cylinder, R::Frame, FVector(0.1f, 0, B * 0.55f), FVector(0.6f, 0.03f, 0.03f)));   // long gun
				Engines(O, 1, B * 0.35f, 0.f);
			};
			Shade(TEXT("SH"), 0.13f, false, false);
			Shade(TEXT("SK"), 0.15f, true, false);
			Shade(TEXT("SA"), 0.14f, false, true);
		}
		{	// corvettes: a small wedge
			TArray<FSFShipPart>& O = M.Add(TEXT("CVT"));
			O.Add(P(S::Box, R::Hull, FVector(-0.15f, 0, 0), FVector(0.7f, 0.3f, 0.14f)));
			O.Add(P(S::Cone, R::Hull, FVector(0.35f, 0, 0), FVector(0.3f, 0.3f, 0.14f)));
			Bridge(O, 0.0f, 0, 0.07f, FVector(0.2f, 0.16f, 0.08f));
			Engines(O, 2, 0.06f, 0.09f);
		}
		{	// gunboat: a chevron with a gun on the nose
			TArray<FSFShipPart>& O = M.Add(TEXT("GB"));
			O.Add(P(S::Cone, R::Hull, FVector(0.05f, 0, 0), FVector(0.9f, 0.5f, 0.14f)));
			O.Add(P(S::Box, R::Armor, FVector(-0.15f, 0.18f, 0), FVector(0.5f, 0.1f, 0.1f)));
			O.Add(P(S::Box, R::Armor, FVector(-0.15f, -0.18f, 0), FVector(0.5f, 0.1f, 0.1f)));
			O.Add(P(S::Cylinder, R::Frame, FVector(0.38f, 0, 0.06f), FVector(0.25f, 0.04f, 0.04f)));
			Engines(O, 2, 0.06f, 0.18f);
		}
		{	// troop transport and ammo ship: a spine carrying cargo modules
			auto Supply = [&](const TCHAR* Code, int32 Modules, bool bTall)
			{
				TArray<FSFShipPart>& O = M.Add(Code);
				O.Add(P(S::Box, R::Frame, FVector(0, 0, 0), FVector(0.9f, 0.05f, 0.05f)));
				O.Add(P(S::Box, R::Hull, FVector(0.4f, 0, 0), FVector(0.14f, 0.12f, 0.1f)));
				Bridge(O, 0.4f, 0, 0.05f, FVector(0.08f, 0.08f, 0.04f));
				for (int32 i = 0; i < Modules; ++i)
				{
					const float X = 0.25f - i * 0.55f / FMath::Max(1, Modules - 1);
					O.Add(P(S::Box, R::Hull, FVector(X, 0.06f, 0), FVector(0.11f, 0.09f, bTall ? 0.14f : 0.1f)));
					O.Add(P(S::Box, R::Hull, FVector(X, -0.06f, 0), FVector(0.11f, 0.09f, bTall ? 0.14f : 0.1f)));
				}
				Engines(O, 2, 0.04f, 0.05f);
			};
			Supply(TEXT("AP"), 4, true);
			Supply(TEXT("AE"), 5, false);
		}
		{	// outpost: a hub, a ring and docking arms
			TArray<FSFShipPart>& O = M.Add(TEXT("STN"));
			O.Add(P(S::Ball, R::Hull, FVector(0, 0, 0), FVector(0.3f, 0.3f, 0.2f)));
			O.Add(P(S::Cylinder, R::Armor, FVector(0, 0, 0), FVector(0.9f, 0.9f, 0.03f), false));
			O.Add(P(S::Cylinder, R::Deck, FVector(0, 0, 0.005f), FVector(0.75f, 0.75f, 0.03f), false));
			for (int32 i = 0; i < 4; ++i)
			{
				const float A = i * HALF_PI;
				O.Add(P(S::Box, R::Frame, FVector(0.25f * FMath::Cos(A), 0.25f * FMath::Sin(A), 0.02f), i % 2 ? FVector(0.04f, 0.4f, 0.03f) : FVector(0.4f, 0.04f, 0.03f)));
			}
			Emitter(O, FVector(0, 0, 0.1f), 0.03f);
		}
		return M;
	}
	const TMap<FString, TArray<FSFShipPart>>& All() { static const TMap<FString, TArray<FSFShipPart>> M = Build(); return M; }
	const TArray<FSFShipPart>& Plain()
	{
		static const TArray<FSFShipPart> O = [] { TArray<FSFShipPart> X; Hull(X, 0.16f, 0.12f); Engines(X, 1, 0.04f, 0.f); return X; }();
		return O;
	}
}

const TArray<FSFShipPart>& SFShips::Recipe(const FString& TypeCode)
{
	const TArray<FSFShipPart>* R = All().Find(TypeCode);
	return R ? *R : Plain();
}

double SFShips::LengthKm(const FString& T)
{
	static const TMap<FString, double> L = {
		{TEXT("BB"), 0.7}, {TEXT("CV"), 0.64}, {TEXT("CVL"), 0.5}, {TEXT("CA"), 0.5}, {TEXT("CLAA"), 0.44}, {TEXT("SK"), 0.4},
		{TEXT("SH"), 0.36}, {TEXT("SA"), 0.36}, {TEXT("DD"), 0.3}, {TEXT("DDE"), 0.3}, {TEXT("DE"), 0.24}, {TEXT("FF"), 0.2},
		{TEXT("CVT"), 0.14}, {TEXT("GB"), 0.12}, {TEXT("AP"), 0.6}, {TEXT("AE"), 0.6}, {TEXT("STN"), 3.0}};
	const double* V = L.Find(T);
	return V ? *V : 0.2;
}

bool SFShips::HasRecipe(const FString& TypeCode) { return All().Contains(TypeCode); }

TArray<FString> SFShips::KnownTypes() { TArray<FString> K; All().GetKeys(K); return K; }

const TArray<FVector>& SFShips::ModelEnginePoints(const FString& TypeCode)
{
	static TMap<FString, TArray<FVector>> Cache;
	if (const TArray<FVector>* Found = Cache.Find(TypeCode)) return *Found;
	TArray<FVector>& Out = Cache.Add(TypeCode);
	const FString Dir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Ships"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(Dir, TypeCode + TEXT(".mounts.json")))
	    && !FFileHelper::LoadFileToString(Text, *FPaths::Combine(Dir, TypeCode + TEXT(".model.json")))) return Out;
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid()) return Out;
	const double Len = Root->HasField(TEXT("length_m")) ? Root->GetNumberField(TEXT("length_m")) : 0.0;
	const TArray<TSharedPtr<FJsonValue>>* Empties = nullptr;
	if (Len <= 0 || !Root->TryGetArrayField(TEXT("empties"), Empties)) return Out;
	for (const TSharedPtr<FJsonValue>& V : *Empties)
	{
		const TSharedPtr<FJsonObject> O = V->AsObject(); FString Name;
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!O || !O->TryGetStringField(TEXT("name"), Name) || !Name.StartsWith(TEXT("Engine")) || !O->TryGetArrayField(TEXT("pos"), A) || A->Num() < 3) continue;
		const FVector P = FromGltf((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber(), 1.0 / Len);
		// a second row of nozzles below the first sits on the same spot seen from above: one glow for both
		if (!Out.ContainsByPredicate([&](const FVector& Q) { return FVector2D::Distance(FVector2D(Q), FVector2D(P)) < 0.01; })) Out.Add(P);
	}
	return Out;
}

TArray<FVector> SFShips::EnginePoints(const FString& TypeCode, bool bModel)
{
	if (bModel) if (const TArray<FVector>& M = ModelEnginePoints(TypeCode); M.Num() > 0) return M;
	TArray<FVector> Out;
	for (const FSFShipPart& Pt : Recipe(TypeCode))
		if (Pt.Role == ESFPartRole::Engine) Out.Add(Pt.Pos - FVector(Pt.Size.X * 0.5f, 0, 0));
	return Out;
}

bool SFShips::ShowsModel(bool bOwn, bool bShip, bool bIdentified, bool bLost, const FString& TypeCode)
{
	if (!bShip || TypeCode.IsEmpty() || TypeCode == TEXT("?") || TypeCode == TEXT("T")) return false;
	return bOwn || (bIdentified && !bLost);
}

float SFShips::TurretAngle(float Want, float Min, float Max)
{
	for (float A : {Want, Want + 360.f, Want - 360.f, Want + 720.f, Want - 720.f}) if (A >= Min && A <= Max) return A;
	auto Gap = [](float A, float B) { return FMath::Abs(FMath::FindDeltaAngleDegrees(A, B)); };
	return Gap(Want, Min) <= Gap(Want, Max) ? Min : Max;
}

float SFShips::ModelBlend(float LengthPx) { return FMath::Clamp((LengthPx - ModelStartPx) / (ModelFullPx - ModelStartPx), 0.f, 1.f); }

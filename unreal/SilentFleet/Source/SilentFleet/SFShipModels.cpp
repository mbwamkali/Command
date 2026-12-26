#include "SFShipModels.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "SFBattleManager.h"
#include "SFTableController.h"

namespace
{
	const float WreckRollS = 150.f;   // a fresh wreck rolls over and settles during this long (game seconds)
	const float WreckShowS = 600.f;   // and stays on the table as long as its HUD marker does
	const float WreckRollDeg = 70.f;

	// basic colours by part and look (own, enemy, wreck); the side shows mostly in the hull tint
	FLinearColor RoleColor(ESFPartRole R, int32 Look)
	{
		const FLinearColor OwnTint = FLinearColor::FromSRGBColor(FColor(150, 185, 215));
		const FLinearColor FoeTint = FLinearColor::FromSRGBColor(FColor(215, 150, 140));
		const FLinearColor WreckC = FLinearColor::FromSRGBColor(FColor(70, 72, 70));
		const FLinearColor& Tint = Look == 0 ? OwnTint : FoeTint;
		if (Look == 2) return R == ESFPartRole::Engine || R == ESFPartRole::Emitter || R == ESFPartRole::Glass ? WreckC * 0.5f : WreckC;
		switch (R)
		{
		case ESFPartRole::Hull: return Tint;
		case ESFPartRole::Armor: return Tint * 0.62f;
		case ESFPartRole::Deck: return FLinearColor::FromSRGBColor(FColor(120, 124, 126));
		case ESFPartRole::Frame: return FLinearColor::FromSRGBColor(FColor(52, 56, 60));
		case ESFPartRole::Emitter: return FLinearColor(1.f, 0.97f, 0.9f);   // white hot, never blue
		case ESFPartRole::Engine: return Look == 0 ? FLinearColor(0.55f, 0.85f, 1.f) : FLinearColor(1.f, 0.55f, 0.35f);
		case ESFPartRole::Glass: return FLinearColor::FromSRGBColor(FColor(30, 70, 90));
		default: return Tint;
		}
	}
	ESFPartRole RoleFromSlot(const FString& Name)
	{
		if (Name.Contains(TEXT("Armor"))) return ESFPartRole::Armor;
		if (Name.Contains(TEXT("EngineGlow"))) return ESFPartRole::Engine;
		if (Name.Contains(TEXT("Emitter")) || Name.Contains(TEXT("Lance"))) return ESFPartRole::Emitter;
		if (Name.Contains(TEXT("Glass"))) return ESFPartRole::Glass;
		if (Name.Contains(TEXT("Frame")) || Name.Contains(TEXT("Radiator"))) return ESFPartRole::Frame;
		if (Name.Contains(TEXT("Crew"))) return ESFPartRole::Deck;
		return ESFPartRole::Hull;
	}
	template <class T> T* Load(const TCHAR* Path) { return LoadObject<T>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); }
}

FLinearColor ASFShipModels::TableColor() { return FLinearColor::FromSRGBColor(FColor(18, 48, 47)); }

ASFShipModels::ASFShipModels()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork; // after the controller has moved the view
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void ASFShipModels::BeginPlay()
{
	Super::BeginPlay();
	bOff = FParse::Param(FCommandLine::Get(), TEXT("SFNoModels"));
	if (bOff) return;
	Cube = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Cylinder = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	Cone = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Cone.Cone"));
	Sphere = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* Plane = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Plane.Plane"));
	// the ship material made by Tools/import_models.py (Color x baked vertex shading, emissive Glow), else the engine's basic one
	UMaterialInterface* Base = FPackageName::DoesPackageExist(TEXT("/Game/SF/M_SFShip")) ? Load<UMaterialInterface>(TEXT("/Game/SF/M_SFShip.M_SFShip")) : nullptr;
	if (!Base) Base = Load<UMaterialInterface>(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Cube || !Cylinder || !Cone || !Sphere || !Plane || !Base) { UE_LOG(LogTemp, Warning, TEXT("SFShipModels: engine basic shapes missing, no 3D ships")); bOff = true; return; }

	// materials: one per part role and look, shared by every ship
	for (int32 Look = 0; Look < 3; ++Look)
		for (int32 R = 0; R < int32(ESFPartRole::Count); ++R)
		{
			UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
			M->SetVectorParameterValue(TEXT("Color"), RoleColor(ESFPartRole(R), Look));
			const bool bHot = Look != 2 && (ESFPartRole(R) == ESFPartRole::Emitter || ESFPartRole(R) == ESFPartRole::Engine);
			M->SetScalarParameterValue(TEXT("Glow"), bHot ? 3.f : 0.f); // only on M_SFShip; the basic material has no glow
			Mats.Add(M);
		}

	// the table itself: a big plane under the ships, kept under the camera. Lit like the ships, so its colour is
	// scaled to land near the HUD's table colour (tune with -SFBackdropGain=).
	float Gain = 1.0f; FParse::Value(FCommandLine::Get(), TEXT("SFBackdropGain="), Gain);
	Backdrop = NewObject<UStaticMeshComponent>(this, TEXT("Backdrop"));
	Backdrop->SetStaticMesh(Plane);
	Backdrop->SetupAttachment(RootComponent);
	Backdrop->SetCastShadow(false);
	Backdrop->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	UMaterialInstanceDynamic* BM = UMaterialInstanceDynamic::Create(Base, this);
	BM->SetVectorParameterValue(TEXT("Color"), TableColor() * Gain);
	BM->SetScalarParameterValue(TEXT("Roughness"), 1.f);
	BM->SetScalarParameterValue(TEXT("Specular"), 0.f);
	Backdrop->SetMaterial(0, BM);
	Backdrop->RegisterComponent();
	Keep.Add(BM);

	// light: a key from high up the north-west, a weak fill from the other side, no shadows (ships float in space)
	auto Light = [&](FRotator Rot, float Intensity, int32 Priority)
	{
		UDirectionalLightComponent* C = NewObject<UDirectionalLightComponent>(this);
		C->SetMobility(EComponentMobility::Movable);
		C->SetupAttachment(RootComponent);
		C->SetWorldRotation(Rot);
		C->SetIntensity(Intensity);
		C->SetCastShadows(false);
		C->ForwardShadingPriority = Priority; // the key light wins forward shading; the fill only adds light
		C->RegisterComponent();
		Keep.Add(C);
	};
	float Lux = 3.0f; FParse::Value(FCommandLine::Get(), TEXT("SFLightLux="), Lux);
	Light(FRotator(-58.f, -35.f, 0.f), Lux, 1);
	Light(FRotator(-40.f, 150.f, 0.f), Lux * 0.3f, 0);
	bReady = true;
}

UStaticMesh* ASFShipModels::MeshFor(ESFPartShape S) const
{
	switch (S) { case ESFPartShape::Cylinder: return Cylinder; case ESFPartShape::Cone: return Cone; case ESFPartShape::Ball: return Sphere; default: return Cube; }
}

UMaterialInstanceDynamic* ASFShipModels::Mat(ESFPartRole Role, int32 Look) { return Mats[Look * int32(ESFPartRole::Count) + int32(Role)]; }

void ASFShipModels::Paint(FModel& M, bool bOwn, bool bWreck)
{
	const int32 Look = bWreck ? 2 : bOwn ? 0 : 1;
	if (M.bImported)
		for (UStaticMeshComponent* C : M.Parts)
		{
			const TArray<FName> Slots = C->GetMaterialSlotNames();
			for (int32 i = 0; i < C->GetNumMaterials(); ++i) C->SetMaterial(i, Mat(Slots.IsValidIndex(i) ? RoleFromSlot(Slots[i].ToString()) : ESFPartRole::Hull, Look));
		}
	else for (int32 i = 0; i < M.Parts.Num(); ++i) M.Parts[i]->SetMaterial(0, Mat(M.Roles[i], Look));
	M.bOwn = bOwn; M.bWreck = bWreck;
}

namespace { FVector T_Inverse(const FQuat& Rot, const FVector& Loc, const FVector& P) { return Rot.UnrotateVector(P - Loc); } }

ASFShipModels::FModel ASFShipModels::Acquire(const FString& Type, bool bOwn, bool bWreck)
{
	FModel M;
	const int32 Idx = Free.IndexOfByPredicate([&](const FModel& F) { return F.Type == Type; });
	if (Idx != INDEX_NONE) { M = Free[Idx]; Free.RemoveAtSwap(Idx); }
	else
	{
		M.Type = Type;
		M.Root = NewObject<USceneComponent>(this);
		M.Root->SetupAttachment(RootComponent);
		M.Root->RegisterComponent();
		Keep.Add(M.Root);
		auto Part = [&](UStaticMesh* Mesh) -> UStaticMeshComponent*
		{
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
			C->SetStaticMesh(Mesh);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCastShadow(false);
			C->SetupAttachment(M.Root);
			C->RegisterComponent();
			Keep.Add(C);
			return C;
		};
		// a real model from the art thread wins over the recipe (imported to /Game/Ships/<TYPE>)
		if (!Imported.Contains(Type))
		{
			UStaticMesh* Found = nullptr;
			const FString Pkg = FString::Printf(TEXT("/Game/Ships/%s"), *Type);
			if (FPackageName::DoesPackageExist(Pkg)) Found = Load<UStaticMesh>(*FString::Printf(TEXT("%s.%s"), *Pkg, *Type));
			if (Found) { Keep.Add(Found); UE_LOG(LogTemp, Log, TEXT("SFShipModels: using imported %s"), *Pkg); }
			Imported.Add(Type, Found);
		}
		UStaticMesh* Real = Imported.FindRef(Type);
		const FTurretSet* TS = TurretSetFor(Type);
		if (TS)
		{
			// hull and turning turrets, all at one scale: the ship's length is 100 uu at root scale 1
			const double K = 100.0 / TS->LengthCm;
			UStaticMeshComponent* H = Part(TS->Hull);
			H->SetRelativeScale3D(FVector(K));
			// the models' origin is at deck height: put the drive line (engines, the hull's long axis) at table height,
			// so a tilted view keeps the hull and engine glow on the marker; else the middle of its bounds
			M.LiftZ = -(TS->bHasHub ? TS->HubCm.Z : TS->bHasEngines ? TS->EngineZCm : TS->Hull->GetBounds().Origin.Z) * K;
			if (TS->bHasHub) M.Pivot = FVector2D(TS->HubCm.X, TS->HubCm.Y) * K;
			M.bImported = true; M.Parts.Add(H);
			for (const FTurretSet::FMount& Mt : TS->Mounts)
			{
				UStaticMeshComponent* C = Part(Mt.Mesh);
				C->SetRelativeLocation(Mt.PosCm * K);
				C->SetRelativeRotation(Mt.Rot);
				C->SetRelativeScale3D(FVector(K));
				M.Parts.Add(C);
				FTurret T; T.C = C; T.Mount = Mt.Rot; T.Min = Mt.Min; T.Max = Mt.Max; T.Angle = FMath::Clamp(0.f, Mt.Min, Mt.Max); T.bCoast = Mt.bCoast;
				M.Turrets.Add(T);
			}
			// each Coast_ muzzle belongs to the nearest coast turret: keep it in that part's own space
			for (const FVector& Mz : TS->CoastCm)
			{
				FTurret* Best = nullptr; double BestD = 0;
				for (FTurret& T : M.Turrets) if (T.bCoast && !T.bHasMuzzle) { const double D = FVector::DistSquared(T.C->GetRelativeLocation(), Mz * K); if (!Best || D < BestD) { Best = &T; BestD = D; } }
				if (Best) { Best->Muzzle = T_Inverse(Best->Mount, Best->C->GetRelativeLocation(), Mz * K) / K; Best->bHasMuzzle = true; }
			}
		}
		else if (Real)
		{
			// imported at 1 uu = 1 cm, bow +X, centred: scale so its length is one ship length (100 uu at root scale 1)
			UStaticMeshComponent* C = Part(Real);
			const float Len = FMath::Max(1.f, float(Real->GetBounds().BoxExtent.X * 2.0));
			C->SetRelativeScale3D(FVector(100.f / Len));
			M.LiftZ = -Real->GetBounds().Origin.Z * 100.0 / Len;
			M.bImported = true; M.Parts.Add(C);
		}
		else
			for (const FSFShipPart& Pt : SFShips::Recipe(Type))
			{
				// basic shapes are 100 uu across, centred; cylinders and cones stand on Z, so lay them along X
				UStaticMeshComponent* C = Part(MeshFor(Pt.Shape));
				C->SetRelativeLocation(Pt.Pos * 100.f);
				const bool bLay = (Pt.Shape == ESFPartShape::Cylinder || Pt.Shape == ESFPartShape::Cone) && Pt.bAlongX;
				if (bLay)
				{
					// pitch -90 turns the shape's +Z to +X (bow); its local X then runs down and Y stays starboard
					C->SetRelativeRotation(FRotator(Pt.bBack ? 90.f : -90.f, 0.f, 0.f));
					C->SetRelativeScale3D(FVector(Pt.Size.Z, Pt.Size.Y, Pt.Size.X));
				}
				else C->SetRelativeScale3D(Pt.Size);
				M.Parts.Add(C); M.Roles.Add(Pt.Role);
			}
		M.bOwn = !bOwn; // force a paint below
	}
	if (M.bOwn != bOwn || M.bWreck != bWreck || !M.bUsed) Paint(M, bOwn, bWreck);
	M.bUsed = true;
	M.Root->SetVisibility(true, true);
	return M;
}

const ASFShipModels::FTurretSet* ASFShipModels::TurretSetFor(const FString& Type)
{
	if (const TSharedPtr<FTurretSet>* Found = TurretSets.Find(Type)) return Found->Get();
	TSharedPtr<FTurretSet>& Set = TurretSets.Add(Type);
	// made by Tools/import_models.py from the art thread's turning/ folder: <TYPE>_Hull, <TYPE>_TurretA.., <TYPE>.mounts.json
	const FString JsonPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Ships"), Type + TEXT(".mounts.json"));
	const FString HullPkg = FString::Printf(TEXT("/Game/Ships/%s_Hull"), *Type);
	FString Text;
	if (!FPackageName::DoesPackageExist(HullPkg) || !FFileHelper::LoadFileToString(Text, *JsonPath)) return nullptr;
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid()) { UE_LOG(LogTemp, Warning, TEXT("SFShipModels: bad %s"), *JsonPath); return nullptr; }
	auto Vec = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Key, double Scale) -> FVector
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!O->TryGetArrayField(Key, A) || A->Num() < 3) return FVector::ZeroVector;
		return SFShips::FromGltf((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber(), Scale);
	};
	TSharedPtr<FTurretSet> S = MakeShared<FTurretSet>();
	S->Hull = Load<UStaticMesh>(*FString::Printf(TEXT("%s.%s_Hull"), *HullPkg, *Type));
	S->LengthCm = FMath::Max(1.0, Root->GetNumberField(TEXT("length_m")) * 100.0);
	if (!S->Hull) return nullptr;
	Keep.Add(S->Hull);
	const TArray<TSharedPtr<FJsonValue>>* Empties = nullptr;
	if (Root->TryGetArrayField(TEXT("empties"), Empties))
	{
		double Sum = 0; int32 N = 0;
		for (const TSharedPtr<FJsonValue>& V : *Empties)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject(); FString Name;
			if (!O || !O->TryGetStringField(TEXT("name"), Name)) continue;
			if (Name.StartsWith(TEXT("Engine"))) { Sum += Vec(O, TEXT("pos"), 100.0).Z; ++N; }
			else if (Name.StartsWith(TEXT("Coast_"))) S->CoastCm.Add(Vec(O, TEXT("pos"), 100.0));
			else if (Name == TEXT("Hub_01")) { S->HubCm = Vec(O, TEXT("pos"), 100.0); S->bHasHub = true; }
		}
		if (N) { S->EngineZCm = Sum / N; S->bHasEngines = true; }
	}
	const TArray<TSharedPtr<FJsonValue>>* Mounts = nullptr;
	if (Root->TryGetArrayField(TEXT("mounts"), Mounts))
		for (const TSharedPtr<FJsonValue>& V : *Mounts)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject(); if (!O) continue;
			FString Mesh; O->TryGetStringField(TEXT("mesh"), Mesh);            // "bb-turret-a"
			FString Letter; Mesh.Split(TEXT("-"), nullptr, &Letter, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
			const FString Name = FString::Printf(TEXT("%s_Turret%s"), *Type, *Letter.ToUpper());
			UStaticMesh* TM = Load<UStaticMesh>(*FString::Printf(TEXT("/Game/Ships/%s.%s"), *Name, *Name));
			if (!TM) { UE_LOG(LogTemp, Warning, TEXT("SFShipModels: no turret mesh %s"), *Name); continue; }
			Keep.Add(TM);
			FTurretSet::FMount Mt; Mt.Mesh = TM; Mt.PosCm = Vec(O, TEXT("pos"), 100.0);
			const FVector Fwd = Vec(O, TEXT("forward"), 1.0).GetSafeNormal(), Up = Vec(O, TEXT("up"), 1.0).GetSafeNormal();
			Mt.Rot = FRotationMatrix::MakeFromXZ(Fwd.IsNearlyZero() ? FVector::ForwardVector : Fwd, Up.IsNearlyZero() ? FVector::UpVector : Up).ToQuat();
			const TArray<TSharedPtr<FJsonValue>>* Turn = nullptr;
			if (O->TryGetArrayField(TEXT("turn"), Turn) && Turn->Num() >= 2) { Mt.Min = float((*Turn)[0]->AsNumber()); Mt.Max = float((*Turn)[1]->AsNumber()); }
			FString Kind; Mt.bCoast = O->TryGetStringField(TEXT("kind"), Kind) && Kind == TEXT("coast");
			S->Mounts.Add(Mt);
		}
	UE_LOG(LogTemp, Log, TEXT("SFShipModels: %s in parts, %d turrets"), *Type, S->Mounts.Num());
	Set = S;
	return Set.Get();
}

void ASFShipModels::AimTurrets(FModel& M, const FVector* GunTarget, const FVector* CoastTarget, float RealDt)
{
	const float MaxStep = 45.f * RealDt; // degrees a turret can turn per real second: visible, not instant
	for (FTurret& T : M.Turrets)
	{
		float Want = FMath::Clamp(0.f, T.Min, T.Max); // nothing to aim at: back to rest
		const FVector* Target = T.bCoast ? CoastTarget : GunTarget;
		if (Target)
		{
			// the target in the mount's own frame (X along the guns at rest, Z its up); Unreal yaw is minus the models' angle
			const FTransform MountW = FTransform(T.Mount, T.C->GetRelativeLocation()) * M.Root->GetComponentTransform();
			const FVector D = MountW.InverseTransformVectorNoScale(*Target - MountW.GetLocation());
			if (FVector2D(D.X, D.Y).SizeSquared() > 1e-6)
			{
				// a target this mount can't reach across its own ship: stay at rest rather than swing the long way to a stop
				const float Raw = -FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
				const float A = SFShips::TurretAngle(Raw, T.Min, T.Max);
				// a coast battery whose target is just past its stop (the sim measures its arc from the station's centre) waits at the stop
				if (FMath::Abs(FMath::FindDeltaAngleDegrees(A, Raw)) < (T.bCoast ? 15.f : 0.5f)) Want = A;
			}
		}
		T.Angle += FMath::Clamp(Want - T.Angle, -MaxStep, MaxStep); // the range is one stretch, so turn straight through it
		T.C->SetRelativeRotation(T.Mount * FRotator(0.f, -T.Angle, 0.f).Quaternion());
	}
	M.CoastWorld.Reset();
	for (const FTurret& T : M.Turrets) if (T.bHasMuzzle) M.CoastWorld.Add(T.C->GetComponentTransform().TransformPosition(T.Muzzle));
}

void ASFShipModels::Release(int32 Key)
{
	FModel M;
	if (!Live.RemoveAndCopyValue(Key, M)) return;
	M.Root->SetVisibility(false, true);
	Free.Add(M);
}

void ASFShipModels::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Shown = 0;
	if (!bReady) return;
	ASFTableController* PC = Cast<ASFTableController>(GetWorld()->GetFirstPlayerController());
	ASFBattleManager* B = PC ? PC->Battle() : nullptr;
	if (!B) return;
	// the table view shows flat outlines only: the ships stay in the plot until they can stand on the glass
	Backdrop->SetVisibility(!PC->bTableView);
	if (PC->bTableView)
	{
		TArray<int32> All; Live.GetKeys(All);
		for (int32 K : All) Release(K);
		LastRealTime = -1.0;
		return;
	}
	const FSFTableMap& Map = PC->Map;
	const double PxPerKm = B->UnitsPerKm / Map.UnitsPerPixel;

	// backdrop: centred under the view and a little bigger than it (the plane mesh is 100 uu square)
	// it lies 20 m under the ships; when the view tilts, slide it north so it stays under the screen
	const double C = FMath::Clamp(Map.Tilt, 0.2, 1.0), TanTilt = FMath::Sqrt(1.0 - C * C) / C;
	const double Span = FMath::Max(Map.W, Map.H / C) * Map.UnitsPerPixel * 1.6;
	Backdrop->SetWorldLocation(FVector(Map.Center.X + 2000.0 * TanTilt, Map.Center.Y, -2000.0));
	Backdrop->SetWorldScale3D(FVector(Span / 100.0, Span / 100.0, 1.0));

	TSet<int32> Want;
	auto OnScreen = [&](const FVector& L, double Px) { const FVector2D P = Map.ToScreen(L); return P.X > -Px && P.Y > -Px && P.X < Map.W + Px && P.Y < Map.H + Px; };
	auto Place = [&](int32 Key, const FString& Type, bool bOwn, bool bWreck, const FVector& At, float Heading, double LenKm, float Roll, float Sink)
	{
		FModel* M = Live.Find(Key);
		if (M && (M->Type != Type)) { Release(Key); M = nullptr; }
		if (!M) M = &Live.Add(Key, Acquire(Type, bOwn, bWreck));
		else if (M->bOwn != bOwn || M->bWreck != bWreck) Paint(*M, bOwn, bWreck);
		const double L = LenKm * B->UnitsPerKm; // ship length in uu
		// the ship's middle sits at table height, so a tilted view keeps it centred on its marker
		// a station's hub (not its model origin) sits on the marker, so it turns in place about it
		const FRotator Rot(0.f, Heading, Roll);
		const FVector Off = Rot.RotateVector(FVector(M->Pivot.X, M->Pivot.Y, 0.0)) * (L / 100.0);
		M->Root->SetWorldLocationAndRotation(FVector(At.X - Off.X, At.Y - Off.Y, (M->LiftZ / 100.0 - Sink) * L), Rot);
		M->Root->SetWorldScale3D(FVector(L / 100.0));
		M->MarkerAt = At;
		Want.Add(Key);
		++Shown;
	};

	const TArray<FSFTableMarker> Markers = B->GetMarkers();
	TArray<FSFShot> Shots; TArray<FSFHit> Hits; TArray<FSFFlak> Flak; float SimT = 0.f;
	B->GetWeaponsFire(Shots, Hits, Flak, SimT);
	const double Now = GetWorld()->GetRealTimeSeconds();
	const float RealDt = LastRealTime < 0.0 ? 0.f : float(FMath::Min(Now - LastRealTime, 0.25));
	LastRealTime = Now;
	for (const FSFTableMarker& Mk : Markers)
	{
		const bool bShip = Mk.Kind == ESFObjKind::Ship;
		if (!SFShips::ShowsModel(Mk.bOwn, bShip, Mk.Level == ESFContactLevel::Identified, Mk.bLost, Mk.TypeCode)) continue;
		const double LenPx = Mk.LengthKm * PxPerKm;
		if (LenPx < SFShips::ModelStartPx || !OnScreen(Mk.Location, LenPx)) continue;
		Place(Mk.Id, Mk.TypeCode, Mk.bOwn, false, Mk.Location, Mk.Heading, Mk.LengthKm, 0.f, 0.f);
		FModel* M = Live.Find(Mk.Id);
		if (!M || M->Turrets.Num() == 0) continue;
		// turrets follow what the ship is shooting at (a shell just fired from here), else the nearest enemy ship in
		// gun range, else go back to rest. Looks only: the sim decides who fires.
		// coast batteries follow only coast shells, the other guns only theirs
		for (const FSFShot& S : Shots)
			if (S.bOwn == Mk.bOwn && FVector::Dist2D(S.Origin, Mk.Location) < 0.5 * B->UnitsPerKm)
			{
				if (S.bCoast) { M->CoastAt = S.Aim; M->CoastUntil = Now + 8.0; }
				else { M->AimAt = S.Aim; M->AimUntil = Now + 4.0; }
			}
		const FVector* CoastTarget = Now < M->CoastUntil ? &M->CoastAt : nullptr;
		FVector CoastNearest = FVector::ZeroVector;
		if (!CoastTarget && M->CoastWorld.Num() > 0)
		{
			// batteries train on the nearest enemy ship within their 50 km reach before they fire, so the barrels are there first
			double Best = FMath::Square(55.0 * B->UnitsPerKm);
			for (const FSFTableMarker& O : Markers)
				if (O.bOwn != Mk.bOwn && O.Kind == ESFObjKind::Ship && !O.bLost)
				{
					const double D2 = FVector::DistSquared2D(O.Location, Mk.Location);
					if (D2 < Best) { Best = D2; CoastNearest = O.Location; CoastTarget = &CoastNearest; }
				}
		}
		const FVector* Target = Now < M->AimUntil ? &M->AimAt : nullptr;
		FVector Nearest = FVector::ZeroVector;
		if (!Target)
		{
			const double Reach = (Mk.GunMaxKm > 0.f ? Mk.GunMaxKm : 40.0) * B->UnitsPerKm;
			double Best = Reach * Reach;
			for (const FSFTableMarker& O : Markers)
				if (O.bOwn != Mk.bOwn && O.Kind == ESFObjKind::Ship && !O.bLost)
				{
					const double D2 = FVector::DistSquared2D(O.Location, Mk.Location);
					if (D2 < Best) { Best = D2; Nearest = O.Location; Target = &Nearest; }
				}
		}
		AimTurrets(*M, Target, CoastTarget, RealDt);
	}
	// wrecks roll over and settle, then stay as dark hulks while their marker lasts
	for (const FSFWreck& K : B->GetWrecks())
	{
		if (K.AgeSeconds > WreckShowS || K.TypeCode == TEXT("?") || K.TypeCode.IsEmpty()) continue;
		const double LenKm = SFShips::LengthKm(K.TypeCode);
		const double LenPx = LenKm * PxPerKm;
		if (LenPx < SFShips::ModelStartPx || !OnScreen(K.Location, LenPx)) continue;
		const float T = FMath::Clamp(K.AgeSeconds / WreckRollS, 0.f, 1.f), Ease = T * T * (3.f - 2.f * T);
		Place(-1000000 - K.Id, K.TypeCode, K.bOwn, true, K.Location, K.Heading, LenKm, WreckRollDeg * Ease, 0.08f * Ease);
	}
	TArray<int32> Drop;
	for (const TPair<int32, FModel>& E : Live) if (!Want.Contains(E.Key)) Drop.Add(E.Key);
	for (int32 K : Drop) Release(K);
}

void ASFShipModels::MoveCoastShots(TArray<FSFShot>& Shots) const
{
	for (FSFShot& S : Shots)
	{
		if (!S.bCoast) continue;
		for (const TPair<int32, FModel>& E : Live)
		{
			const FModel& M = E.Value;
			if (M.CoastWorld.Num() == 0 || FVector::Dist2D(M.MarkerAt, S.Origin) > 50.0) continue; // within 500 m of the station's centre
			const FVector* Best = nullptr; double BestD = 0;
			for (const FVector& W : M.CoastWorld) { const double D = FVector::DistSquared2D(W, S.Aim); if (!Best || D < BestD) { Best = &W; BestD = D; } }
			const double All = FVector::Dist2D(S.Origin, S.Aim), Frac = All > 0 ? FMath::Clamp(FVector::Dist2D(S.Origin, S.Location) / All, 0.0, 1.0) : 1.0;
			const FVector From(Best->X, Best->Y, S.Origin.Z);
			S.Location = FMath::Lerp(From, S.Aim, Frac); S.Origin = From;
			break;
		}
	}
}

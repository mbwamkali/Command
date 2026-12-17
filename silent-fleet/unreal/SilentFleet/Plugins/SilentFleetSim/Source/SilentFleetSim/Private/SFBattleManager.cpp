#include "SFBattleManager.h"
#include "SFSimSession.h"

#include "DrawDebugHelpers.h"
#include "Engine/World.h"

#include "sf/battle.hpp"
#include "sf/world.hpp"
#include "table.hpp"

namespace
{
	FString ToF(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
	double LerpAngle(double A, double B, double T) { return A + sf::angleDiff(A, B) * T; }
}

ASFBattleManager::ASFBattleManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = false;
}

ASFBattleManager::~ASFBattleManager() = default;

void ASFBattleManager::BeginPlay()
{
	Super::BeginPlay();
	FString Error;
	if (!StartBattle(Error)) UE_LOG(LogTemp, Error, TEXT("Silent Fleet: %s"), *Error);
}

bool ASFBattleManager::StartBattle(FString& Error)
{
	Sim = MakeUnique<FSFSimSession>();
	Accum = 0.0;
	if (!Sim->Load(Scenario, Error)) { Sim.Reset(); return false; }
	return true;
}

void ASFBattleManager::SetTimeRate(float Rate) { TimeRate = FMath::Clamp(Rate, 0.f, 600.f); }

FString ASFBattleManager::GetClockText() const
{
	return Sim && Sim->IsLoaded() ? ToF(Sim->Table()->reporter().clock(Sim->World()->time())) : FString(TEXT("--:--:--"));
}

void ASFBattleManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Sim || !Sim->IsLoaded()) return;
	if (TimeRate > 0.f && !Sim->World()->result().over)
	{
		Accum += double(DeltaSeconds) * TimeRate;
		int32 Steps = 0;
		while (Accum >= 1.0 && Steps < 2000)
		{
			Accum -= 1.0; ++Steps;
			if (Sim->Step() >= 2 && TimeRate > SlowDownTo) { TimeRate = SlowDownTo; Accum = FMath::Frac(Accum); }
		}
	}
	if (bDrawDebug) DrawDebugTable();
}

FVector ASFBattleManager::KmToWorld(FVector2D Km) const
{
	// sim: x east, y north. Table: +X north, +Y east, so compass headings equal Unreal yaw.
	return GetActorLocation() + FVector(Km.Y * UnitsPerKm, Km.X * UnitsPerKm, 0.0);
}

FVector2D ASFBattleManager::WorldToKm(FVector W) const
{
	const FVector L = W - GetActorLocation();
	return FVector2D(L.Y / UnitsPerKm, L.X / UnitsPerKm);
}

TArray<FSFTableMarker> ASFBattleManager::GetMarkers() const
{
	TArray<FSFTableMarker> Out;
	if (!Sim || !Sim->IsLoaded()) return Out;
	const double A = FMath::Clamp(Accum, 0.0, 1.0); // how far we are between the last step and the next
	const sf::TableFrame F = Sim->Table()->frame(FoldKm);
	for (const sf::TableMarker& M : F.markers)
	{
		FSFTableMarker R;
		R.Id = M.v.id; R.bOwn = M.v.own; R.Kind = ESFObjKind(uint8(M.v.kind));
		R.Level = ESFContactLevel(uint8(M.v.level)); R.bLost = M.v.lost;
		R.TypeCode = ToF(M.typeCode); R.Label = ToF(M.label); R.SubLabel = ToF(M.subLabel);
		R.ClassName = ToF(M.className); R.UnitLabel = ToF(M.unitLabel);
		const sf::Vec2 P = M.v.prevPos + (M.v.pos - M.v.prevPos) * A;
		R.Location = KmToWorld(FVector2D(P.x, P.y));
		R.Heading = float(sf::normDeg(LerpAngle(M.v.prevHeading, M.v.heading, A)));
		R.ErrorKm = float(M.v.errorKm); R.Count = M.v.count; R.bCloaked = M.cloaked;
		R.FoldedInto = M.foldedInto;
		for (const std::string& T : M.foldedTypes) R.FoldedTypes.Add(ToF(T));
		R.bHasCourse = M.hasCourse; R.CourseTo = KmToWorld(FVector2D(M.courseTo.x, M.courseTo.y));
		R.RadarKm = float(M.ranges.radarSurface_km); R.AirRadarKm = float(M.ranges.radarAir_km);
		R.GunKm = float(M.ranges.gun_km); R.HearingKm = float(M.ranges.hearing_km); R.PingKm = float(M.ranges.ping_km);
		R.HullFrac = float(M.hullFrac); R.ShieldFrac = float(M.shieldFrac); R.Speed = ToF(M.speed);
		Out.Add(MoveTemp(R));
	}
	return Out;
}

TArray<FSFLogLine> ASFBattleManager::GetLog(int32 MaxLines) const
{
	TArray<FSFLogLine> Out;
	if (!Sim || !Sim->IsLoaded()) return Out;
	const sf::TableFrame F = Sim->Table()->frame(0);
	for (const sf::TableLogLine& L : *F.log)
	{
		if (Out.Num() >= MaxLines) break;
		FSFLogLine R; R.Clock = ToF(Sim->Table()->reporter().clock(L.t)); R.Priority = L.prio; R.Text = ToF(L.text);
		Out.Add(MoveTemp(R));
	}
	return Out;
}

FString ASFBattleManager::OrderMove(int32 ShipId, FVector WorldLocation)
{
	if (!Sim || !Sim->IsLoaded()) return TEXT("No battle running.");
	const FVector2D K = WorldToKm(WorldLocation);
	return ToF(Sim->World()->orderMove(ShipId, sf::Vec2(K.X, K.Y)));
}

FString ASFBattleManager::OrderSpeed(int32 ShipId, ESFSpeed Speed)
{
	if (!Sim || !Sim->IsLoaded()) return TEXT("No battle running.");
	return ToF(Sim->World()->orderSpeed(ShipId, sf::SpeedSet(uint8(Speed))));
}

void ASFBattleManager::DrawDebugTable() const
{
	UWorld* W = GetWorld(); if (!W) return;
	const FColor Own(124, 200, 255), Foe(255, 90, 78), Unknown(242, 226, 139);
	for (const FSFTableMarker& M : GetMarkers())
	{
		if (M.FoldedInto >= 0 || M.Kind == ESFObjKind::Torpedo) continue;
		const FColor C = M.bOwn ? Own : (M.TypeCode == TEXT("?") ? Unknown : Foe);
		const float Size = 0.6f * UnitsPerKm * (M.Kind == ESFObjKind::Air ? 0.5f : 1.f);
		const FVector Fwd = FRotator(0.f, M.Heading, 0.f).Vector();
		const FVector Right = FVector(-Fwd.Y, Fwd.X, 0.f);
		const FVector Bow = M.Location + Fwd * Size, P = M.Location - Fwd * Size * 0.6f + Right * Size * 0.5f, S = M.Location - Fwd * Size * 0.6f - Right * Size * 0.5f;
		DrawDebugLine(W, Bow, P, C); DrawDebugLine(W, P, S, C); DrawDebugLine(W, S, Bow, C);
		FString Text = M.Label;
		if (M.FoldedTypes.Num()) Text += TEXT(" +") + FString::Join(M.FoldedTypes, TEXT(" "));
		DrawDebugString(W, M.Location + FVector(0, Size, 0), Text, nullptr, C, 0.f, false, 1.f);
		if (M.bOwn && M.Kind == ESFObjKind::Ship && M.RadarKm > 0)
			DrawDebugCircle(W, M.Location, M.RadarKm * UnitsPerKm, 64, FColor(124, 200, 255, 40), false, -1.f, 0, 0.f, FVector(1, 0, 0), FVector(0, 1, 0), false);
		if (M.bHasCourse) DrawDebugLine(W, M.Location, M.CourseTo, Own);
	}
}

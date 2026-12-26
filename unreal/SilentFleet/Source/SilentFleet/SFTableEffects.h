// Close-range effects on the table, drawn on the HUD canvas over the ships: engine glow, shield flashes and hull
// hits, damage smoke and fires, wreck fires, and weapons fire (tracers, muzzle flashes, torpedo launches and trails,
// flak bursts, AA missile trails, close-in mount fire). Only what the player's side can see reaches here: the sim filters fire and hits by side.
#pragma once

#include "CoreMinimal.h"
#include "SFTableMap.h"
#include "SFTableTypes.h"

class UCanvas;
class ASFBattleManager;

class FSFTableEffects
{
public:
	// call once per HUD frame before Draw: takes this step's fire and hits from the battle
	void Update(const ASFBattleManager& B, const TArray<FSFTableMarker>& Markers, double RealTime);
	void Draw(UCanvas* Canvas, const FSFTableMap& Map, double PxPerKm, const TArray<FSFTableMarker>& Markers, const TArray<FSFWreck>& Wrecks, double RealTime, bool bModels, float Scale = 1.f); // Scale: the picture's pixels per monitor pixel (the glass is finer)
	int32 LiveEffects() const { return Bursts.Num(); }

private:
	enum class EBurst : uint8 { Shield, Hull, Torpedo, Miss, Muzzle, Launch, Flak };
	struct FBurst { EBurst Kind; FVector At; int32 ShipId; bool bOwnFire; double Start; float Life; uint32 Seed; int32 Count = 1; };
	TArray<FBurst> Bursts;
	TArray<FSFShot> Shots;
	TArray<FSFShot> Missiles, Ciws; // air defence mix: AA missiles in flight; close-in mounts firing this step
	double CiwsAt = -1.0;           // real time the current close-in fire arrived (it shows briefly)
	TMap<int32, TArray<FVector>> Trails; // torpedo id -> recent positions, newest last
	TSet<int32> SeenTorps;
	float LastSimTime = -1.f;
	bool bPrimed = false;
};

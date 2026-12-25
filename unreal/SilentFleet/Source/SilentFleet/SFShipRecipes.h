// Simple 3D ships for the zoomed-in table: each class is built from a few basic shapes (box, cylinder, cone, ball).
// Sizes are fractions of the ship's length, so one recipe fits whatever length the sim gives the class.
// Axes: X = bow, Y = starboard, Z = up (Unreal's own), origin at the ship's centre.
// Real models from the art thread replace a recipe when /Game/Ships/<TYPE> exists (see SFShipModels).
#pragma once

#include "CoreMinimal.h"

enum class ESFPartShape : uint8 { Box, Cylinder, Cone, Ball };
enum class ESFPartRole : uint8 { Hull, Armor, Deck, Frame, Emitter, Engine, Glass, Count };

struct FSFShipPart
{
	ESFPartShape Shape = ESFPartShape::Box;
	ESFPartRole Role = ESFPartRole::Hull;
	FVector Pos = FVector::ZeroVector;   // centre, in ship lengths
	FVector Size = FVector(1, 1, 1);     // full size along ship X, Y, Z, in ship lengths
	// cylinders and cones lie along X when true (cones point to the bow, or to the stern with bBack); else they stand up
	bool bAlongX = true;
	bool bBack = false;
};

namespace SFShips
{
	// the parts for a type code (BB, CV, DD ...); unknown codes get a plain hull
	const TArray<FSFShipPart>& Recipe(const FString& TypeCode);
	// true if the type has a recipe of its own rather than the plain fallback
	bool HasRecipe(const FString& TypeCode);
	// ship length in km by type (2 x the sim's radius_km), for wrecks, which carry no length of their own
	double LengthKm(const FString& TypeCode);
	// every type code the recipes know
	TArray<FString> KnownTypes();
	// engine exhausts, in ship lengths (stern end of each Engine part): engine glow is drawn there.
	// bModel: the imported model is on screen, so use its Engine_ empties (from Content/Ships/<TYPE>.mounts.json or
	// <TYPE>.model.json, written by Tools/import_models.py) when it has any; the recipe stays the fallback.
	TArray<FVector> EnginePoints(const FString& TypeCode, bool bModel = false);
	// the imported model's Engine_ empties in ship lengths (X bow, Y starboard, Z up), points that overlap seen from
	// above merged; empty when the model or its json isn't there. Read once per type.
	const TArray<FVector>& ModelEnginePoints(const FString& TypeCode);
	// a 3D model is shown only for what the player is allowed to see in detail: own ships, and enemy ships
	// identified and still held (not "?" contacts, lost tracks, aircraft or torpedoes)
	bool ShowsModel(bool bOwn, bool bShip, bool bIdentified, bool bLost, const FString& TypeCode);
	// how far the silhouette has given way to the model, 0..1, from the ship's length on screen in pixels
	float ModelBlend(float LengthPx);
	// a turret's turn angle (degrees, the models' sign: positive to port about the mount's up) for a wanted angle:
	// the wanted angle, or it +-360, if inside [Min, Max] (a range can run past 180); else the nearer end
	float TurretAngle(float WantDeg, float MinDeg, float MaxDeg);
	// glTF axes (X bow, Y up, Z starboard, metres) to Unreal (X bow, Y starboard, Z up, cm)
	inline FVector FromGltf(double X, double Y, double Z, double Scale = 100.0) { return FVector(X, Z, Y) * Scale; }
	constexpr float ModelStartPx = 45.f, ModelFullPx = 90.f;
}

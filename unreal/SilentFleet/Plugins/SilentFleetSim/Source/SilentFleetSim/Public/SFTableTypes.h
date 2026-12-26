// Blueprint-friendly copies of the sim's table frame (see textsim/src/report/table.hpp).
#pragma once

#include "CoreMinimal.h"
#include "SFTableTypes.generated.h"

UENUM(BlueprintType)
enum class ESFObjKind : uint8 { Ship, Air, Torpedo };

UENUM(BlueprintType)
enum class ESFContactLevel : uint8 { None, Blip, Contact, Identified };

UENUM(BlueprintType)
enum class ESFSpeed : uint8 { Stop, Quiet, Cruise, Flank };

UENUM(BlueprintType)
enum class ESFTargetKind : uint8 { None, Contact, OwnShip, Point, Member };

// who an order goes to: the selected ship, its task unit, or its task group
UENUM(BlueprintType)
enum class ESFScope : uint8 { Ship, Unit, Group };

// One entry of the order menu (see textsim/include/sf/menu.hpp): only orders this selection can be given now.
USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFMenuItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Category;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Label;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Verb;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Arg;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFTargetKind Target = ESFTargetKind::None;
};

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFTableMarker
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Id = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwn = false;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFObjKind Kind = ESFObjKind::Ship;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFContactLevel Level = ESFContactLevel::Identified;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bLost = false;
	// what orders call it: own callsign ("bb1") or contact designation ("K3")
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Desig;
	// "BB", "CV", "CLAA"... or "?" until identified
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString TypeCode;
	// own ship "BB-1"; contact "K3" or "K3 · BB"
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Label;
	// own ship name; contact class name, "unknown contact" or "last known"
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString SubLabel;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString ClassName;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString UnitLabel;
	// interpolated between sim steps, in world units on the table plane
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Location = FVector::ZeroVector;
	// compass degrees, 0 = north (+X), 90 = east (+Y), same as Unreal yaw
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float Heading = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float ErrorKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Count = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bCloaked = false;
	// own escorts folded into their unit leader's marker point at the leader here (-1 = drawn on its own)
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 FoldedInto = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") TArray<FString> FoldedTypes;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bHasCourse = false;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector CourseTo = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float RadarKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float AirRadarKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float GunKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float HearingKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float PingKm = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float HullFrac = 1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float ShieldFrac = 1.f;
	// own ships with AA missiles (air defence mix): missiles left and full load. SamsMax 0 = carries none
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 SamsLeft = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 SamsMax = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Speed;
	// ships of known class: hull length, so silhouettes can be drawn to scale when zoomed in close
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float LengthKm = 0.f;
	// gun reach: own ships and identified enemy ships. GunKm is effective range, GunMaxKm what an attack order fires out to
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float GunMaxKm = 0.f;
	// own ships: what was ordered, what the captain is actually doing, and whether the two differ
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Ordered;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Doing;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOffOrders = false;
	// enemy ships: 0 nothing yet, 1 rough bands, 2 close look, 3 exact (testing); estimates 0..1, -1 unknown
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 StatusLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float HullEst = -1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float ShieldEst = -1.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Status;
};

// A ship destroyed during the battle, where it died. AgeSeconds: game time since it went.
USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFWreck
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Id = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwn = false;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString TypeCode;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Label;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float Heading = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") float AgeSeconds = 0.f;
};

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFLogLine
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Clock;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Priority = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Text;
};

// Weapons fire seen this step, for the table's effects (zoom-in ships, 2026-12-24).
USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFShot   // a shell in flight
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Origin = FVector::ZeroVector;   // where it was fired from
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Aim = FVector::ZeroVector;      // where it will land
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwn = true;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bCoast = false;  // fired by a station's coast battery (origin is still the station's centre)
};

UENUM(BlueprintType)
enum class ESFHitType : uint8 { AP, HE, Beam, Torpedo };

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFHit     // something landed during the last step (a ship hit, or a miss when ShipId is -1)
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 ShipId = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwnFire = true;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFHitType Type = ESFHitType::AP;
};

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFFlak    // AA fire at a squadron during the last step
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 SquadronId = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwnFire = true;
};

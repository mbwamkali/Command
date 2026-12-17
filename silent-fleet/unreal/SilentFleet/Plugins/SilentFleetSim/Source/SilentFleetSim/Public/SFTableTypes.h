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

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFTableMarker
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Id = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bOwn = false;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFObjKind Kind = ESFObjKind::Ship;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") ESFContactLevel Level = ESFContactLevel::Identified;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") bool bLost = false;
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
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Speed;
};

USTRUCT(BlueprintType)
struct SILENTFLEETSIM_API FSFLogLine
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Clock;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") int32 Priority = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Silent Fleet") FString Text;
};

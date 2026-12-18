#include "SFTablePawn.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"

ASFTablePawn::ASFTablePawn()
{
	bUseControllerRotationPitch = bUseControllerRotationYaw = bUseControllerRotationRoll = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->SetRelativeRotation(FRotator(-90.0, 0.0, 0.0)); // look down; screen up = +X = north
	Camera->ProjectionMode = ECameraProjectionMode::Orthographic;
	Camera->OrthoWidth = 400000.f;
	Camera->bConstrainAspectRatio = false;
}

void ASFTablePawn::SetView(const FVector2D& Center, double OrthoWidth)
{
	SetActorLocation(FVector(Center.X, Center.Y, 100000.0));
	Camera->SetOrthoWidth(float(OrthoWidth));
}

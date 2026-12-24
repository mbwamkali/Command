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
	// the camera sits 1000 m up and the ships at 0: fixed clip planes, because the automatic ones follow the ortho width
	// and cut everything off once zoomed in (the 3D ships and the backdrop came out black)
	Camera->bAutoCalculateOrthoPlanes = false;
	Camera->OrthoNearClipPlane = 10.f;
	Camera->OrthoFarClipPlane = 300000.f;
}

void ASFTablePawn::SetView(const FVector2D& Center, double OrthoWidth)
{
	SetActorLocation(FVector(Center.X, Center.Y, 100000.0));
	Camera->SetOrthoWidth(float(OrthoWidth));
}

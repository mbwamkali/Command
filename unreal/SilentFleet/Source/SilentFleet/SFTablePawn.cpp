#include "SFTablePawn.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "SFTableMap.h"

ASFTablePawn::ASFTablePawn()
{
	bUseControllerRotationPitch = bUseControllerRotationYaw = bUseControllerRotationRoll = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->SetRelativeRotation(FRotator(-90.0, 0.0, 0.0)); // look down; screen up = +X = north (SetView tilts it)
	Camera->ProjectionMode = ECameraProjectionMode::Orthographic;
	Camera->OrthoWidth = 400000.f;
	Camera->bConstrainAspectRatio = false;
	// the camera sits 1000 m up and the ships at 0: fixed clip planes, because the automatic ones follow the ortho width
	// and cut everything off once zoomed in (the 3D ships and the backdrop came out black)
	Camera->bAutoCalculateOrthoPlanes = false;
	// OrthoWidth is the view's width: without this the engine default (keep the vertical field) applied it to the
	// height, and the 3D scene came out at H/W of its size under the HUD
	Camera->bOverrideAspectRatioAxisConstraint = true;
	Camera->AspectRatioAxisConstraint = EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV;
	Camera->OrthoNearClipPlane = 10.f;
	Camera->OrthoFarClipPlane = 300000.f;
	// lines sweep across the glass as you pan: blur would smear them
	Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Camera->PostProcessSettings.MotionBlurAmount = 0.f;
}

void ASFTablePawn::SetView(const FVector2D& Center, double OrthoWidth, double TiltDeg)
{
	// the camera looks at the table centre from 1000 m away along its view line, pitched -90 + tilt
	Camera->SetProjectionMode(ECameraProjectionMode::Orthographic);
	const FRotator Rot(-90.0 + TiltDeg, 0.0, 0.0);
	SetActorLocation(FVector(Center.X, Center.Y, 0.0) - Rot.Vector() * 100000.0);
	Camera->SetRelativeRotation(Rot);
	Camera->SetOrthoWidth(float(OrthoWidth));
}

void ASFTablePawn::SetStand(const FSFTableStand& Stand)
{
	Camera->SetProjectionMode(ECameraProjectionMode::Perspective);
	Camera->SetFieldOfView(float(Stand.FovXDeg())); // horizontal; the aspect rule above keeps it so
	SetActorLocation(Stand.Eye);
	Camera->SetRelativeRotation(Stand.Look);
}

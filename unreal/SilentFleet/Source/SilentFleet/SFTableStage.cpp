#include "SFTableStage.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SFTableMap.h"

namespace { template <class T> T* Load(const TCHAR* Path) { return LoadObject<T>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); } }

ASFTableStage::ASFTableStage()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void ASFTableStage::BeginPlay()
{
	Super::BeginPlay();
	UStaticMesh* Cube = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Plane = Load<UStaticMesh>(TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* Solid = Load<UMaterialInterface>(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	// the engine's unlit material for 3D widgets: shows the texture "SlateUI" as it is, no lighting
	UMaterialInterface* Screen = Load<UMaterialInterface>(TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque_OneSided.Widget3DPassThrough_Opaque_OneSided"));
	if (!Cube || !Plane || !Solid || !Screen) { UE_LOG(LogTemp, Warning, TEXT("SFTableStage: engine shapes or screen material missing, no table view")); return; }

	auto Mesh = [&](UStaticMesh* M, UMaterialInterface* Mat, const FVector& At, const FRotator& Rot, const FVector& SizeCm)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetStaticMesh(M);
		C->SetMaterial(0, Mat);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetupAttachment(RootComponent);
		C->SetRelativeLocationAndRotation(At, Rot);
		C->SetRelativeScale3D(SizeCm / 100.0); // the basic shapes are 100 cm
		C->RegisterComponent();
		Keep.Add(C);
	};
	auto Paint = [&](const FColor& Col, float Rough)
	{
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Solid, this);
		M->SetVectorParameterValue(TEXT("Color"), FLinearColor::FromSRGBColor(Col));
		M->SetScalarParameterValue(TEXT("Roughness"), Rough);
		Keep.Add(M);
		return M;
	};

	Glass = NewObject<UTextureRenderTarget2D>(this);
	Glass->RenderTargetFormat = RTF_RGBA8_SRGB;
	Glass->ClearColor = FLinearColor::Black;
	Glass->bAutoGenerateMips = true; // seen at a slant, the far lines need smaller copies or they shimmer
	Glass->MipsSamplerFilter = TF_Trilinear;
	Glass->Filter = TF_Trilinear;
	Glass->AddressX = Glass->AddressY = TA_Clamp;
	Glass->InitAutoFormat(FSFTableStand::GlassPxW, FSFTableStand::GlassPxH);
	Glass->UpdateResourceImmediate(true);

	UMaterialInstanceDynamic* ScreenM = UMaterialInstanceDynamic::Create(Screen, this);
	ScreenM->SetTextureParameterValue(TEXT("SlateUI"), Glass);
	float Gain = 1.f; FParse::Value(FCommandLine::Get(), TEXT("SFGlassGain="), Gain);
	ScreenM->SetVectorParameterValue(TEXT("TintColorAndOpacity"), FLinearColor(Gain, Gain, Gain, 1.f));
	Keep.Add(ScreenM);

	const FVector G = FSFTableStand::Centre();
	const double W = FSFTableStand::GlassWcm, D = FSFTableStand::GlassDcm, Rim = 17.0, Thick = 14.0;
	// the plane's U runs along its X and V along its Y: turned 90 degrees, U is map east and V is map south
	Mesh(Plane, ScreenM, G, FRotator(0, 90, 0), FVector(W, D, 100.0));

	UMaterialInstanceDynamic* Steel = Paint(FColor(58, 66, 74), 0.45f);
	UMaterialInstanceDynamic* Dark = Paint(FColor(26, 30, 34), 0.6f);
	const double RimZ = G.Z + 1.0 - Thick * 0.5; // its top stands 1 cm proud of the glass
	for (int32 S : {-1, 1})
	{
		Mesh(Cube, Steel, FVector(S * (D + Rim) * 0.5, 0, RimZ), FRotator::ZeroRotator, FVector(Rim, W + 2 * Rim, Thick));
		Mesh(Cube, Steel, FVector(0, S * (W + Rim) * 0.5, RimZ), FRotator::ZeroRotator, FVector(D, Rim, Thick));
	}
	Mesh(Cube, Dark, FVector(0, 0, G.Z - Thick), FRotator::ZeroRotator, FVector(D * 0.96, W * 0.96, Thick));   // under the glass
	Mesh(Cube, Dark, FVector(0, 0, (G.Z - Thick) * 0.5), FRotator::ZeroRotator, FVector(D * 0.5, W * 0.6, G.Z - Thick)); // pedestal
	Mesh(Plane, Paint(FColor(20, 23, 26), 0.8f), FVector::ZeroVector, FRotator::ZeroRotator, FVector(1600, 1600, 100));   // floor

	auto Lamp = [&](const FVector& At, const FLinearColor& Col, float Candela, float Radius)
	{
		UPointLightComponent* L = NewObject<UPointLightComponent>(this);
		L->SetMobility(EComponentMobility::Movable);
		L->SetupAttachment(RootComponent);
		L->SetRelativeLocation(At);
		L->SetIntensityUnits(ELightUnits::Candelas);
		L->SetIntensity(Candela);
		L->SetLightColor(Col);
		L->SetAttenuationRadius(Radius);
		L->SetCastShadows(false);
		L->RegisterComponent();
		Keep.Add(L);
	};
	Lamp(G + FVector(0, 0, 70), FLinearColor(0.35f, 0.85f, 0.85f), 3.f, 500.f);      // the glass's own light on its frame
	Lamp(FVector(-330, -260, 290), FLinearColor(1.f, 0.72f, 0.45f), 6.f, 900.f);     // warm room lamps
	Lamp(FVector(330, 260, 290), FLinearColor(1.f, 0.72f, 0.45f), 6.f, 900.f);
}

void ASFTableStage::SetShown(bool bShow)
{
	if (bShow == bShown) return;
	bShown = bShow;
	RootComponent->SetVisibility(bShow, true);
}

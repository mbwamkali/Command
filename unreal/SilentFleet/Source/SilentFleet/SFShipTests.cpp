// Zoom-in ships: recipes and who gets a 3D model. Headless like the sim tests (filter "SilentFleet").
#include "Misc/AutomationTest.h"
#include "SFShipRecipes.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFShipRecipes, "SilentFleet.Ships.RecipesAndFogOfWar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSFShipRecipes::RunTest(const FString& Parameters)
{
	// every ship class the sim has (abbrev in textsim/data/classes.cfg) has its own recipe, inside one ship length
	static const TCHAR* Classes[] = {TEXT("BB"), TEXT("CV"), TEXT("CVL"), TEXT("CA"), TEXT("CLAA"), TEXT("SK"), TEXT("SH"), TEXT("SA"), TEXT("DD"),
	                                 TEXT("DDE"), TEXT("DE"), TEXT("FF"), TEXT("CVT"), TEXT("GB"), TEXT("AP"), TEXT("AE"), TEXT("STN")};
	for (const TCHAR* C : Classes)
	{
		TestTrue(FString::Printf(TEXT("%s has a recipe"), C), SFShips::HasRecipe(C));
		const TArray<FSFShipPart>& R = SFShips::Recipe(C);
		TestTrue(FString::Printf(TEXT("%s has a hull and a few parts"), C), R.Num() >= 3);
		FBox Box(ForceInit);
		for (const FSFShipPart& P : R) { Box += P.Pos - P.Size * 0.5f; Box += P.Pos + P.Size * 0.5f; }
		TestTrue(FString::Printf(TEXT("%s fits its length (%.2f)"), C, Box.GetSize().X), Box.GetSize().X > 0.85 && Box.GetSize().X < 1.08);
		TestTrue(FString::Printf(TEXT("%s has a length"), C), SFShips::LengthKm(C) > 0.05);
		if (FCString::Strcmp(C, TEXT("STN")) != 0) TestTrue(FString::Printf(TEXT("%s has engines to glow"), C), SFShips::EnginePoints(C).Num() > 0);
	}
	TestFalse(TEXT("An unknown code falls back to a plain hull"), SFShips::HasRecipe(TEXT("ZZ")));
	TestTrue(TEXT("The plain hull still has parts"), SFShips::Recipe(TEXT("ZZ")).Num() > 0);

	// fog of war: a model only for what we may see in detail
	TestTrue(TEXT("Own ship"), SFShips::ShowsModel(true, true, true, false, TEXT("BB")));
	TestTrue(TEXT("Identified enemy"), SFShips::ShowsModel(false, true, true, false, TEXT("BB")));
	TestFalse(TEXT("Enemy not yet identified"), SFShips::ShowsModel(false, true, false, false, TEXT("BB")));
	TestFalse(TEXT("Unknown contact"), SFShips::ShowsModel(false, true, true, false, TEXT("?")));
	TestFalse(TEXT("Lost track"), SFShips::ShowsModel(false, true, true, true, TEXT("BB")));
	TestFalse(TEXT("Aircraft"), SFShips::ShowsModel(true, false, true, false, TEXT("VT")));
	TestFalse(TEXT("Torpedo"), SFShips::ShowsModel(true, false, true, false, TEXT("T")));

	// turrets: inside the range as given, wrapped by 360 when the range runs past 180, else parked at the nearer end
	TestEqual(TEXT("Turret: plain"), SFShips::TurretAngle(30.f, -150.f, 150.f), 30.f);
	TestEqual(TEXT("Turret: range past 180"), SFShips::TurretAngle(170.f, -204.f, 24.f), -190.f);
	TestEqual(TEXT("Turret: parks at the nearer end"), SFShips::TurretAngle(170.f, -150.f, 150.f), 150.f);
	TestEqual(TEXT("Turret: parks at the other end"), SFShips::TurretAngle(-175.f, -150.f, 150.f), -150.f);
	TestTrue(TEXT("glTF up is Unreal Z"), SFShips::FromGltf(0, 1, 0, 1).Equals(FVector(0, 0, 1)));
	TestTrue(TEXT("glTF starboard is Unreal Y"), SFShips::FromGltf(0, 0, 1, 1).Equals(FVector(0, 1, 0)));

	// crossfade
	TestEqual(TEXT("Far out: silhouette only"), SFShips::ModelBlend(20.f), 0.f);
	TestEqual(TEXT("Close: model only"), SFShips::ModelBlend(200.f), 1.f);
	TestTrue(TEXT("Between: both"), SFShips::ModelBlend(60.f) > 0.f && SFShips::ModelBlend(60.f) < 1.f);
	return true;
}

#endif

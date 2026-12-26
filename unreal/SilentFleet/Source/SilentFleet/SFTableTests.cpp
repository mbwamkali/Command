// The table you stand beside: what you point at on the monitor must be what lies there on the glass, from every side.
#include "Misc/AutomationTest.h"
#include "SFTableMap.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFTableStandTest, "SilentFleet.Table.PointAtTheGlass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FSFTableStandTest::RunTest(const FString& Parameters)
{
	const double GW = FSFTableStand::GlassPxW, GH = FSFTableStand::GlassPxH;
	FSFTableStand S; S.W = 1600; S.H = 900;
	for (double Around : {0.0, 45.0, 90.0, 180.0, 270.0, -30.0})
		for (double Lean : {0.0, 0.5, 1.0})
		{
			S.Place(Around, Lean, 0.0, 0.0);
			const FString Where = FString::Printf(TEXT("standing at %.0f, lean %.1f"), Around, Lean);
			// there and back, for points all over the glass that are in front of the eye
			for (double X : {0.1, 0.5, 0.9}) for (double Y : {0.1, 0.5, 0.9})
			{
				const FVector2D G(GW * X, GH * Y); FVector2D On, Back;
				if (!S.GlassToScreen(G, On)) continue;
				TestTrue(TEXT("Line of sight meets the glass, ") + Where, S.ScreenToGlass(On, Back));
				TestTrue(TEXT("Same point comes back, ") + Where, FVector2D::Distance(G, Back) < 0.01);
			}
			FVector2D Mid;
			TestTrue(TEXT("The middle of the glass is in view, ") + Where, S.GlassToScreen(FVector2D(GW, GH) * 0.5, Mid) && Mid.X > 0 && Mid.X < S.W && Mid.Y > 0 && Mid.Y < S.H);
			TestTrue(TEXT("and straight ahead, ") + Where, FMath::Abs(Mid.X - S.W * 0.5) < 1.0);
		}
	// from the south, north is away from you and east is to your right; from the west, east is away and north to your left
	FVector2D N, So, E, W;
	S.Place(0.0, 0.0, 0.0, 0.0);
	S.GlassToScreen(FVector2D(GW * 0.5, 0), N); S.GlassToScreen(FVector2D(GW * 0.5, GH), So); S.GlassToScreen(FVector2D(GW * 0.9, GH * 0.5), E); S.GlassToScreen(FVector2D(GW * 0.1, GH * 0.5), W);
	TestTrue(TEXT("South side: north is up the screen"), N.Y < So.Y);
	TestTrue(TEXT("South side: east is right"), E.X > W.X);
	TestTrue(TEXT("Upright, the near and far edges are both in view"), N.Y > 0 && So.Y < S.H);
	S.Place(90.0, 0.0, 0.0, 0.0);
	S.GlassToScreen(FVector2D(GW * 0.5, 0), N); S.GlassToScreen(FVector2D(GW * 0.5, GH), So); S.GlassToScreen(FVector2D(GW * 0.9, GH * 0.5), E); S.GlassToScreen(FVector2D(GW * 0.1, GH * 0.5), W);
	TestTrue(TEXT("West side: east is away"), E.Y < W.Y);
	TestTrue(TEXT("West side: north is to the left"), N.X < So.X);
	// looking up past the table finds no glass
	FVector2D Out; S.Place(0.0, 0.0, 0.0, 45.0);
	TestFalse(TEXT("The ceiling is not the glass"), S.ScreenToGlass(FVector2D(800, 10), Out));
	return true;
}

#endif

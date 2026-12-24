// Screen <-> table mapping for the top-down view. Table: +X north (screen up), +Y east (screen right).
// Shared by the controller (clicks, pan, zoom) and the HUD (drawing), so both always agree.
#pragma once

#include "CoreMinimal.h"

struct FSFTableMap
{
	FVector2D Center = FVector2D::ZeroVector; // world X (north), Y (east) at screen centre
	double UnitsPerPixel = 100.0;
	double W = 1280, H = 720;
	// tilt: the camera leans back from straight down, which squeezes the table's north-south axis by this much
	// (1 = top-down, cos of the tilt angle). The ship tops at height 0 stay on the same screen spot as their markers.
	double Tilt = 1.0;

	FVector2D ToScreen(const FVector& P) const
	{
		return FVector2D(W * 0.5 + (P.Y - Center.Y) / UnitsPerPixel, H * 0.5 - (P.X - Center.X) * Tilt / UnitsPerPixel);
	}
	FVector ToWorld(const FVector2D& S) const
	{
		return FVector(Center.X - (S.Y - H * 0.5) * UnitsPerPixel / Tilt, Center.Y + (S.X - W * 0.5) * UnitsPerPixel, 0.0);
	}
};

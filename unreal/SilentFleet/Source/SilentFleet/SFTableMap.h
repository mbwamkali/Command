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

// Standing beside the table: where the eye is, and how the glass and the monitor map onto each other.
// Table space is centimetres with the glass centre at Centre: +X is map north, +Y map east, so nothing is mirrored.
// Glass pixels are the pixels of the picture shown on the glass (FSFTableMap's screen space in this view).
struct FSFTableStand
{
	static constexpr double GlassWcm = 300.0, GlassDcm = 170.0;  // the glass: 3.0 m by 1.7 m
	static constexpr int32 GlassPxW = 3072, GlassPxH = 1741;      // its picture
	static FVector Centre() { return FVector(0.0, 0.0, 95.0); }   // glass height above the floor

	FVector Eye = FVector(-200.0, 0.0, 220.0);
	FRotator Look = FRotator(-32.0, 0.0, 0.0);
	double TanHalfV = 0.4663; // vertical half field of view, 25 degrees
	double W = 1280, H = 720; // monitor

	static FVector GlassToTable(const FVector2D& G)
	{
		const double Cm = GlassWcm / GlassPxW;
		return Centre() + FVector((GlassPxH * 0.5 - G.Y) * Cm, (G.X - GlassPxW * 0.5) * Cm, 0.0);
	}
	static bool OnGlass(const FVector2D& G) { return G.X >= 0 && G.Y >= 0 && G.X <= GlassPxW && G.Y <= GlassPxH; }

	// a point in table space on the monitor; false when it is behind the eye
	bool ToScreen(const FVector& P, FVector2D& Out) const
	{
		const FVector L = Look.UnrotateVector(P - Eye); // X forward, Y right, Z up
		if (L.X < 1.0) return false;
		const double Px = H * 0.5 / TanHalfV;
		Out = FVector2D(W * 0.5 + L.Y / L.X * Px, H * 0.5 - L.Z / L.X * Px);
		return true;
	}
	bool GlassToScreen(const FVector2D& G, FVector2D& Out) const { return ToScreen(GlassToTable(G), Out); }
	// the glass pixel under a monitor point; false when the line of sight never meets the glass plane.
	// The answer can lie outside the glass: check OnGlass.
	bool ScreenToGlass(const FVector2D& S, FVector2D& Out) const
	{
		const double Px = H * 0.5 / TanHalfV;
		const FVector D = Look.RotateVector(FVector(1.0, (S.X - W * 0.5) / Px, (H * 0.5 - S.Y) / Px));
		if (D.Z > -1e-4) return false;
		const FVector P = Eye + D * ((Centre().Z - Eye.Z) / D.Z) - Centre();
		const double PxPerCm = GlassPxW / GlassWcm;
		Out = FVector2D(GlassPxW * 0.5 + P.Y * PxPerCm, GlassPxH * 0.5 - P.X * PxPerCm);
		return true;
	}
	double FovXDeg() const { return FMath::RadiansToDegrees(2.0 * FMath::Atan(TanHalfV * W / FMath::Max(H, 1.0))); }

	// stand at the table's edge. AroundDeg: 0 = south side facing north, 90 = west side facing east.
	// Lean: 0 = upright with the whole table in view, 1 = bent over it. GlanceYaw/Pitch: looking around, degrees.
	void Place(double AroundDeg, double Lean, double GlanceYaw, double GlancePitch)
	{
		const double A = FMath::DegreesToRadians(AroundDeg), C = FMath::Cos(A), S = FMath::Sin(A);
		const double Edge = FMath::Abs(C) * GlassDcm * 0.5 + FMath::Abs(S) * GlassWcm * 0.5; // the table's reach toward you
		const double Back = Edge + FMath::Lerp(108.0, 72.0, Lean), Up = FMath::Lerp(127.0, 96.0, Lean);
		Eye = Centre() + FVector(-C * Back, -S * Back, Up);
		const FVector Aim = Centre() + FVector(-C, -S, 0.0) * (Edge * 0.06);
		Look = (Aim - Eye).Rotation();
		Look.Yaw += GlanceYaw; Look.Pitch = FMath::Clamp(Look.Pitch + GlancePitch, -85.0, 30.0);
	}
};

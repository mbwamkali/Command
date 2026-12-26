// Mouse and keyboard on the table.
//   Left click: select a ship or contact (Shift adds/removes own ships).   Left drag: box-select own ships.
//   Middle drag, WASD or arrow keys: pan.   Wheel: zoom at the cursor; over the plot log it scrolls the log.
//   Orders from the panel, right-click and Q/C/F go to every selected ship.   E: exact enemy status (testing).
//   Right click: selected ship sets course there.   Esc: cancel an order waiting for its target.
//   Order menu (right panel): pick Ship / Unit / Task group, a category, then an order; orders that need
//   a target wait for a click on a contact, one of your ships or a point on the table.
//   Space: pause / run.  1-6: pause, 1x, 10x, 60x, 300x, 600x.  Q / C / F: quiet, cruise, flank.
//   R: all radar rings.  G: all gun rings.  N: names.  O: fold / unfold the orders panel.  Home: fit everything.
//   Esc: cancel a waiting order, else open / close the game menu (pauses the battle).  Ctrl+Q: quit at once.
//   H: show / hide the full key list.
//   V: stand beside the table / straight-down plot.  In the table view Z and X walk around it, Alt + left drag looks about.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SFTableMap.h"
#include "SFTableTypes.h"
#include "SFTableController.generated.h"

class ASFBattleManager;
class ASFTableHUD;

UCLASS()
class SILENTFLEET_API ASFTableController : public APlayerController
{
	GENERATED_BODY()

public:
	ASFTableController();
	virtual void PlayerTick(float DeltaTime) override;
	virtual void BeginPlay() override;

	FSFTableMap Map;                  // world <-> the picture of the map: the monitor in the plot view, the glass in the table view
	FSFTableStand Stand;              // table view: glass <-> monitor
	bool bTableView = true;           // standing beside the table (V), else the straight-down plot
	// a point of the map picture on the monitor (the same point in the plot view); false when it can't be seen from here
	bool PictureToScreen(const FVector2D& P, FVector2D& Out) const { Out = P; return !bTableView || Stand.GlassToScreen(P, Out); }
	// the map picture under a monitor point; false off the glass
	bool ScreenToPicture(const FVector2D& S, FVector2D& Out) const { Out = S; return !bTableView || (Stand.ScreenToGlass(S, Out) && FSFTableStand::OnGlass(Out)); }
	// how much bigger lines and marks are drawn on the glass: its picture is finer than the monitor and seen from further off
	static constexpr float GlassLine = 1.8f, GlassMark = 3.0f;
	int32 SelectedId = -1;            // the ship or contact the card shows (the first of a box selection)
	TArray<int32> SelectedIds;        // own ships under orders together (box or Shift-click); empty or one = just SelectedId
	bool bBoxing = false; FVector2D BoxStart, BoxEnd; // box selection being dragged
	int32 LogSkip = 0;                // plot log scrolled back this many lines (0 = newest)
	bool bExactEnemy = false;         // testing: exact enemy status
	bool bHelp = false;               // H: the full key list over the table
	FString SelectionSpec(const FString& MenuSpec) const; // comma list of callsigns when several ships are selected
	bool bAllRadar = false, bAllGuns = false, bNames = true;
	bool bPanelOpen = true; // selected-ship card and order menu; O or its Hide button folds it to a strip
	FString Toast; float ToastLeft = 0.f; // crews' answers and prompts under the top bar

	ESFScope Scope = ESFScope::Ship;
	FString OpenCategory;
	bool bPending = false; FSFMenuItem PendingItem; FString PendingSpec; // order waiting for its target

	// game menu (Menu button or Esc): pauses the battle while open
	enum class EMenu : uint8 { Resume, Restart, Save, Load, Screenshot, Settings, Exit, ExitYes, ExitNo };
	bool bGameMenu = false, bConfirmExit = false;
	FString MenuNote; // "coming later" answers inside the menu
	void OpenGameMenu();
	void CloseGameMenu();
	void MenuAction(EMenu Action);

	ASFBattleManager* Battle() const;
	void FitAll();
	void SetRate(float Rate);

private:
	FVector2D Center = FVector2D::ZeroVector;
	double UnitsPerPixel = 600.0;
	bool bPressed = false, bDragging = false, bFitted = false, bPressOnButton = false;
	double TiltDeg = 0.0, TiltTarget = 0.0;
	static constexpr double TiltMaxDeg = 40.0;
	FString FocusWanted;
	int32 FollowId = -1; // -SFFocus: keep this ship in the middle (screenshots of the 3D ships)
	// -SFTour=all or -SFTour=bb1,cv1,...: one launch visits each own ship close up, screenshots it as SFTour-<callsign>.png, then quits
	TArray<FString> Tour; int32 TourAt = -1; float TourClock = 0.f; double TourFill = 0.6; bool bTourShot = false;
	void TickTour(float DeltaTime);
	bool bPanning = false; FVector2D PanLast;
	FVector2D PressPos, LastPos;
	float RateBeforeMenu = 1.f;
	FString ShotPath;
	int32 ShotInFrames = -1; // screenshot a couple of frames after the menu closes, so the menu isn't in it
	void Quit();
	double Around = 0.0, Lean = 0.0;             // where you stand (degrees around the table) and how far you lean in
	double GlanceYaw = 0.0, GlancePitch = 0.0;   // looking about with Alt + drag; springs back on release
	bool bGlancing = false; FVector2D GlanceLast;
	void SetTableView(bool bTable);
	void MoveStand(float DeltaTime);
	void UpdateMap();
	void ZoomAt(const FVector2D& Screen, double Factor);
	int32 Pick(const FVector2D& Screen) const;
	void Say(const FString& Text) { Toast = Text.TrimEnd(); ToastLeft = 12.f; }
	void Issue(const FSFMenuItem& Item, const FString& Spec, const FString& Target);
	void ClickTable(const FVector2D& Mouse);
	ASFTableHUD* TableHUD() const;
};

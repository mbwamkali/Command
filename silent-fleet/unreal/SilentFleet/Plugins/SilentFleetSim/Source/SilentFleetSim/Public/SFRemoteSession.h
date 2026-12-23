// A battle that runs in sf-service (silent-fleet/textsim, fleet-scale plan 2026-12-23) instead of inside the game.
// It holds only what the service sends this side (fog of war is enforced by the service) and asks the service for
// order menus and crew answers. Plain C++ around Unreal's own sockets, so it also works on Windows.
//   Launch the table with -SFService=127.0.0.1:7300 (see play.sh --service).
#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

#include <string>

class FSocket;
namespace sf { class RemoteTable; struct TableFrame; struct RemoteMenu; }

class SILENTFLEETSIM_API FSFRemoteSession
{
public:
	FSFRemoteSession();
	~FSFRemoteSession();

	// "host:port" (an IPv4 address; port 7300 if left out). Side -1 = the scenario's player side.
	// Joins that side with the table view and waits for the first table frame. False and Error on failure.
	bool Connect(const FString& Address, int32 Side, float FoldKm, FString& Error);
	bool IsConnected() const;
	void Close();

	// Reads everything the service has sent since the last call. Call once per game frame.
	void Poll();

	const sf::TableFrame& Frame() const;
	const sf::RemoteTable& State() const { return *Remote; }
	double Time() const;
	double Rate() const;             // the service clock: sim seconds per real second (0 paused, -1 as fast as it goes)
	bool Over() const;
	FString ClockText(double T) const;
	int32 TakeTopPriority();         // highest event priority since the last call (-1 none)
	double SecondsSinceFrame() const;   // real seconds since the sim last stepped (marker glide)
	int32 PlayerSide() const;

	void SetRate(float Rate);                   // drives the service clock (every client sees the same battle)
	FString Exec(const FString& Command);       // a typed order; returns the crews' answer (also in the plot log)
	bool Menu(int32 ShipId, const TCHAR* Scope, sf::RemoteMenu& Out);   // Scope: "ship", "unit" or "group"
	FString Digest();                           // the service's state fingerprint (tests)

private:
	FSocket* Socket = nullptr;
	TUniquePtr<sf::RemoteTable> Remote;
	std::string InBuf;
	double LastFrameAt = 0.0; int32 FramesSeen = 0;
	bool Send(const std::string& Line);
	bool WaitFor(TFunctionRef<bool()> Done, double TimeoutSeconds);
};

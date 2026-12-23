#include "SFRemoteSession.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

#include "json.hpp"
#include "remote.hpp"

namespace
{
	FString ToF(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
	std::string ToS(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }
}

FSFRemoteSession::FSFRemoteSession() : Remote(MakeUnique<sf::RemoteTable>()) {}
FSFRemoteSession::~FSFRemoteSession() { Close(); }

bool FSFRemoteSession::Connect(const FString& Address, int32 Side, float FoldKm, FString& Error)
{
	Close();
	Remote = MakeUnique<sf::RemoteTable>(); InBuf.clear(); FramesSeen = 0;
	FString Host = Address, PortS;
	int32 Port = 7300;
	if (Address.Split(TEXT(":"), &Host, &PortS, ESearchCase::IgnoreCase, ESearchDir::FromEnd)) Port = FCString::Atoi(*PortS);
	if (Host.IsEmpty() || Host == TEXT("localhost")) Host = TEXT("127.0.0.1");
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SS) { Error = TEXT("no socket subsystem"); return false; }
	TSharedRef<FInternetAddr> Addr = SS->CreateInternetAddr();
	bool bValid = false; Addr->SetIp(*Host, bValid); Addr->SetPort(Port);
	if (!bValid) { Error = FString::Printf(TEXT("'%s' is not an IPv4 address"), *Host); return false; }
	Socket = SS->CreateSocket(NAME_Stream, TEXT("SilentFleetService"), false);
	if (!Socket) { Error = TEXT("could not create a socket"); return false; }
	Socket->SetNoDelay(true);
	if (!Socket->Connect(*Addr)) { Error = FString::Printf(TEXT("no sim service at %s:%d (start it with: textsim/build/sf-service <scenario>)"), *Host, Port); Close(); return false; }
	Socket->SetNonBlocking(true);

	// learn the player's side if asked, then join with the table view
	const std::string Fold = sf::json::exact(double(FoldKm));
	if (Side < 0)
	{
		Send("{\"cmd\":\"hello\",\"side\":-1,\"name\":\"unreal\"}");
		if (!WaitFor([&] { return Remote->joined; }, 5.0)) { Error = TEXT("the service didn't answer"); Close(); return false; }
		Side = Remote->playerSide;
	}
	Send("{\"cmd\":\"hello\",\"side\":" + std::to_string(Side) + ",\"name\":\"unreal\",\"view\":\"table\",\"fold\":" + Fold + ",\"frames\":10,\"feed\":3}");
	if (!WaitFor([&] { return Remote->framesSeen > 0; }, 5.0)) { Error = TEXT("no table picture from the service"); Close(); return false; }
	return true;
}

bool FSFRemoteSession::IsConnected() const { return Socket && Socket->GetConnectionState() == SCS_Connected; }

void FSFRemoteSession::Close()
{
	if (!Socket) return;
	Socket->Close();
	if (ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)) SS->DestroySocket(Socket);
	Socket = nullptr;
}

bool FSFRemoteSession::Send(const std::string& Line)
{
	if (!Socket) return false;
	const std::string S = Line + "\n";
	int32 Off = 0;
	const double Until = FPlatformTime::Seconds() + 2.0;
	while (Off < int32(S.size()))
	{
		int32 Sent = 0;
		if (!Socket->Send(reinterpret_cast<const uint8*>(S.data()) + Off, int32(S.size()) - Off, Sent)) { if (FPlatformTime::Seconds() > Until) return false; FPlatformProcess::Sleep(0.001f); continue; }
		Off += Sent;
	}
	return true;
}

void FSFRemoteSession::Poll()
{
	if (!Socket) return;
	uint32 Pending = 0; uint8 Buf[65536];
	while (Socket->HasPendingData(Pending) && Pending > 0)
	{
		int32 Read = 0;
		if (!Socket->Recv(Buf, int32(FMath::Min<uint32>(Pending, sizeof(Buf))), Read) || Read <= 0) break;
		InBuf.append(reinterpret_cast<const char*>(Buf), size_t(Read));
	}
	size_t Start = 0, End;
	while ((End = InBuf.find('\n', Start)) != std::string::npos)
	{
		std::string Line = InBuf.substr(Start, End - Start);
		if (!Line.empty() && Line.back() == '\r') Line.pop_back();
		const double Before = Remote->frame().t;
		// positions glide from the step before to the latest one: restart the glide only when the sim has stepped
		if (Remote->apply(Line) == "table") { if (FramesSeen == 0 || Remote->frame().t != Before) LastFrameAt = FPlatformTime::Seconds(); ++FramesSeen; }
		Start = End + 1;
	}
	InBuf.erase(0, Start);
}

bool FSFRemoteSession::WaitFor(TFunctionRef<bool()> Done, double TimeoutSeconds)
{
	const double Until = FPlatformTime::Seconds() + TimeoutSeconds;
	while (FPlatformTime::Seconds() < Until)
	{
		Poll();
		if (Done()) return true;
		if (!IsConnected()) return false;
		FPlatformProcess::Sleep(0.002f);
	}
	return false;
}

const sf::TableFrame& FSFRemoteSession::Frame() const { return Remote->frame(); }
double FSFRemoteSession::Time() const { return Remote->t; }
double FSFRemoteSession::Rate() const { return Remote->paused ? 0.0 : Remote->rate; }
bool FSFRemoteSession::Over() const { return Remote->over; }
FString FSFRemoteSession::ClockText(double T) const { return ToF(Remote->clockText(T)); }
int32 FSFRemoteSession::TakeTopPriority() { return Remote->takeTopPrio(); }
double FSFRemoteSession::SecondsSinceFrame() const { return FPlatformTime::Seconds() - LastFrameAt; }
int32 FSFRemoteSession::PlayerSide() const { return Remote->side; }

void FSFRemoteSession::SetRate(float Rate)
{
	if (Rate <= 0.f) Send("{\"cmd\":\"clock\",\"pause\":true}");
	else Send("{\"cmd\":\"clock\",\"rate\":" + sf::json::exact(double(Rate)) + "}");
}

FString FSFRemoteSession::Exec(const FString& Command)
{
	const int32 Before = Remote->replies;
	if (!Send("{\"cmd\":\"exec\",\"text\":" + sf::json::quote(ToS(Command)) + "}")) return TEXT("Lost the sim service.");
	if (!WaitFor([&] { return Remote->replies > Before; }, 3.0)) return TEXT("The sim service didn't answer.");
	// the answer also went into the plot log; ask for a fresh picture so it shows at once
	Send("{\"cmd\":\"view\"}");
	return ToF(Remote->replyText);
}

bool FSFRemoteSession::Menu(int32 ShipId, const TCHAR* Scope, sf::RemoteMenu& Out)
{
	const int32 Before = Remote->menus;
	if (!Send("{\"cmd\":\"menu\",\"ship\":" + std::to_string(ShipId) + ",\"scope\":\"" + ToS(Scope) + "\"}")) return false;
	if (!WaitFor([&] { return Remote->menus > Before; }, 3.0)) return false;
	Out = Remote->menu;
	return Out.ok;
}

FString FSFRemoteSession::Digest()
{
	const int32 Before = Remote->replies;
	Send("{\"cmd\":\"digest\"}");
	if (!WaitFor([&] { return Remote->replies > Before; }, 3.0)) return FString();
	return ToF(Remote->replyText);
}

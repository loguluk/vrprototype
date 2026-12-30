#include "EllicLanDiscovery.h"
#include "IPAddress.h"
#include "Misc/NetworkVersion.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

namespace
{
	constexpr int32 DiscoveryPort = 14045;
	const ANSICHAR* Query = "ELLIC_DISCOVER_V1";
}

FEllicLanDiscovery::~FEllicLanDiscovery() { Close(); }

void FEllicLanDiscovery::Close()
{
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
}

bool FEllicLanDiscovery::Open(bool bServer)
{
	Close();
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SS) return false;
	Socket = SS->CreateSocket(NAME_DGram, TEXT("ELLIC LAN discovery"), false);
	if (!Socket) return false;
	Socket->SetNonBlocking(true);
	Socket->SetBroadcast(true);
	TSharedRef<FInternetAddr> Local = SS->CreateInternetAddr();
	Local->SetAnyAddress();
	Local->SetPort(bServer ? DiscoveryPort : 0);
	if (!Socket->Bind(*Local)) { Close(); return false; }
	return true;
}

void FEllicLanDiscovery::Probe()
{
	if (!Socket) return;
	TSharedRef<FInternetAddr> Target = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
	Target->SetBroadcastAddress();
	Target->SetPort(DiscoveryPort);
	int32 Sent = 0;
	Socket->SendTo(reinterpret_cast<const uint8*>(Query), FCStringAnsi::Strlen(Query), Sent, *Target);
}

void FEllicLanDiscovery::Serve(int32 NetPort, bool bBoss)
{
	if (!Socket) return;
	for (int32 i = 0; i < 8; ++i)
	{
		uint8 Buffer[256];
		int32 Read = 0;
		TSharedRef<FInternetAddr> Sender = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
		if (!Socket->RecvFrom(Buffer, sizeof(Buffer) - 1, Read, *Sender)) break;
		Buffer[Read] = 0;
		if (FCStringAnsi::Strcmp(reinterpret_cast<const ANSICHAR*>(Buffer), Query) != 0) continue;
		const FString Reply = FString::Printf(TEXT("ELLIC_SERVER_V1|%s|%d|%u"),
			bBoss ? TEXT("Boss") : TEXT("Arena"), NetPort, FNetworkVersion::GetLocalNetworkVersion());
		FTCHARToUTF8 Utf8(*Reply);
		int32 Sent = 0;
		Socket->SendTo(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent, *Sender);
	}
}

bool FEllicLanDiscovery::Receive(FString& OutAddress, bool& bOutBoss)
{
	if (!Socket) return false;
	for (int32 i = 0; i < 8; ++i)
	{
		uint8 Buffer[256];
		int32 Read = 0;
		TSharedRef<FInternetAddr> Sender = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
		if (!Socket->RecvFrom(Buffer, sizeof(Buffer) - 1, Read, *Sender)) break;
		Buffer[Read] = 0;
		TArray<FString> Fields;
		FString(UTF8_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Buffer))).ParseIntoArray(Fields, TEXT("|"));
		if (Fields.Num() != 4 || Fields[0] != TEXT("ELLIC_SERVER_V1")
			|| (Fields[1] != TEXT("Boss") && Fields[1] != TEXT("Arena"))) continue;
		const int32 Port = FCString::Atoi(*Fields[2]);
		const uint32 Version = FCString::Strtoui64(*Fields[3], nullptr, 10);
		if (Port < 1 || Port > 65535 || Version != FNetworkVersion::GetLocalNetworkVersion()) continue;
		OutAddress = FString::Printf(TEXT("%s:%d"), *Sender->ToString(false), Port);
		bOutBoss = Fields[1] == TEXT("Boss");
		return true;
	}
	return false;
}

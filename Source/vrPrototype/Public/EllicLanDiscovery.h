#pragma once

#include "CoreMinimal.h"

class FSocket;

/** Small LAN fallback: clients broadcast, host replies by unicast on the correct interface. */
class FEllicLanDiscovery
{
public:
	~FEllicLanDiscovery();
	bool Open(bool bServer);
	void Close();
	void Probe();
	void Serve(int32 NetPort, bool bBoss);
	bool Receive(FString& OutAddress, bool& bOutBoss);
private:
	FSocket* Socket = nullptr;
};

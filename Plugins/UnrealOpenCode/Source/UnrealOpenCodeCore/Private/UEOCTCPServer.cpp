// Copyright Epic Games, Inc. All Rights Reserved.

#include "UEOCTCPServer.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY(LogUEOCTCPServer);

FUEOCTCPServer::FUEOCTCPServer()
{
}

FUEOCTCPServer::~FUEOCTCPServer()
{
	RequestStop();
}

bool FUEOCTCPServer::Start(int32 StartPort, int32 MaxPort)
{
	if ((bool)bIsRunning)
	{
		UE_LOG(LogUEOCTCPServer, Warning, TEXT("TCP server already running on port %d"), BoundPort);
		return true;
	}

	if (MaxPort < StartPort)
	{
		MaxPort = StartPort + 10;
	}

	bool bBound = false;
	for (int32 Port = StartPort; Port <= MaxPort; ++Port)
	{
		if (TryBindPort(Port))
		{
			bBound = true;
			break;
		}
	}

	if (!bBound)
	{
		UE_LOG(LogUEOCTCPServer, Error,
			TEXT("Failed to bind TCP server on any port in range [%d, %d]"), StartPort, MaxPort);
		return false;
	}

	bStopRequested.AtomicSet(false);
	Thread = FRunnableThread::Create(this, TEXT("UEOCTCPServer"), 0, TPri_Normal);
	if (!Thread)
	{
		UE_LOG(LogUEOCTCPServer, Error, TEXT("Failed to create TCP server thread"));
		DestroyListenerSocket();
		return false;
	}

	UE_LOG(LogUEOCTCPServer, Log, TEXT("TCP server started on port %d"), BoundPort);
	return true;
}

void FUEOCTCPServer::RequestStop()
{
	bStopRequested.AtomicSet(true);

	if (Thread)
	{
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}

	DisconnectClient();
	DestroyListenerSocket();
}

void FUEOCTCPServer::SendJsonResponse(const FString& JsonResponse)
{
	OutgoingJsonQueue.Enqueue(JsonResponse);
}

void FUEOCTCPServer::Tick()
{
	FString JsonRequest;
	while (IncomingJsonQueue.Dequeue(JsonRequest))
	{
		if (OnRawRequestReceived.IsBound())
		{
			OnRawRequestReceived.Execute(JsonRequest);
		}
		else
		{
			UE_LOG(LogUEOCTCPServer, Warning,
				TEXT("Received request but no handler bound. Dropping message."));
		}
	}
}

bool FUEOCTCPServer::Init()
{
	return true;
}

uint32 FUEOCTCPServer::Run()
{
	bIsRunning.AtomicSet(true);

	UE_LOG(LogUEOCTCPServer, Log, TEXT("TCP server thread running, listening on port %d"), BoundPort);

	while (!(bool)bStopRequested)
	{
		// Accept all pending connections. Multiple OpenCode MCP server processes
		// may connect at once, so all of them must be served concurrently.
		TryAcceptConnection();

		for (int32 ClientIndex = Clients.Num() - 1; ClientIndex >= 0; --ClientIndex)
		{
			TSharedPtr<FClientConnection> Client = Clients[ClientIndex];
			if (!Client.IsValid() || !Client->Socket)
			{
				Clients.RemoveAt(ClientIndex);
				continue;
			}

			TArray<FString> Messages;
			if (!ReadMessages(*Client, Messages))
			{
				UE_LOG(LogUEOCTCPServer, Warning, TEXT("MCP client disconnected (read error)"));
				CloseClient(ClientIndex);
				continue;
			}

			for (const FString& Message : Messages)
			{
				if (!Message.IsEmpty())
				{
					IncomingJsonQueue.Enqueue(Message);
				}
			}

			if (Client->Socket && Client->Socket->GetConnectionState() == SCS_ConnectionError)
			{
				UE_LOG(LogUEOCTCPServer, Warning, TEXT("MCP client connection lost"));
				CloseClient(ClientIndex);
			}
		}

		FString OutgoingJson;
		while (OutgoingJsonQueue.Dequeue(OutgoingJson))
		{
			// Responses carry the request id; broadcasting lets the requesting
			// MCP client pick its own response and the others ignore it.
			for (int32 ClientIndex = Clients.Num() - 1; ClientIndex >= 0; --ClientIndex)
			{
				TSharedPtr<FClientConnection> Client = Clients[ClientIndex];
				if (!Client.IsValid() || !Client->Socket || !WriteMessage(*Client, OutgoingJson))
				{
					CloseClient(ClientIndex);
				}
			}
		}

		FPlatformProcess::Sleep(IdleSleepSeconds);
	}

	bIsRunning.AtomicSet(false);
	return 0;
}

void FUEOCTCPServer::Stop()
{
	bStopRequested.AtomicSet(true);
}

void FUEOCTCPServer::Exit()
{
	UE_LOG(LogUEOCTCPServer, Log, TEXT("TCP server thread exiting"));
	DisconnectClient();
}

bool FUEOCTCPServer::TryBindPort(int32 Port)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SocketSubsystem)
	{
		UE_LOG(LogUEOCTCPServer, Error, TEXT("Failed to get socket subsystem"));
		return false;
	}

	FSocket* NewSocket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("UEOCTCPServer"), false);
	if (!NewSocket)
	{
		UE_LOG(LogUEOCTCPServer, Error, TEXT("Failed to create listener socket"));
		return false;
	}

	NewSocket->SetReuseAddr(true);
	NewSocket->SetNonBlocking(true);
	NewSocket->SetRecvErr();

	TSharedRef<FInternetAddr> BindAddr = SocketSubsystem->CreateInternetAddr();
	BindAddr->SetIp(FIPv4Address::InternalLoopback.Value);
	BindAddr->SetPort(Port);

	if (!NewSocket->Bind(*BindAddr))
	{
		UE_LOG(LogUEOCTCPServer, Log, TEXT("Port %d in use, trying next..."), Port);
		SocketSubsystem->DestroySocket(NewSocket);
		return false;
	}

	if (!NewSocket->Listen(1))
	{
		UE_LOG(LogUEOCTCPServer, Error, TEXT("Failed to listen on port %d"), Port);
		SocketSubsystem->DestroySocket(NewSocket);
		return false;
	}

	DestroyListenerSocket();

	ListenerSocket = NewSocket;
	BoundPort = Port;

	UE_LOG(LogUEOCTCPServer, Log, TEXT("Bound to port %d"), Port);
	return true;
}

bool FUEOCTCPServer::TryAcceptConnection()
{
	if (!ListenerSocket)
	{
		return false;
	}

	bool bAcceptedAny = false;
	for (;;)
	{
		bool bHasPendingConnection = false;
		if (!ListenerSocket->HasPendingConnection(bHasPendingConnection) || !bHasPendingConnection)
		{
			break;
		}

		FSocket* NewClient = ListenerSocket->Accept(TEXT("MCP Client"));
		if (!NewClient)
		{
			break;
		}

		NewClient->SetNonBlocking(true);
		NewClient->SetRecvErr();

		TSharedPtr<FClientConnection> Client = MakeShared<FClientConnection>();
		Client->Socket = NewClient;
		Clients.Add(Client);
		bClientConnected.AtomicSet(true);
		bAcceptedAny = true;

		UE_LOG(LogUEOCTCPServer, Log, TEXT("MCP client connected from %s (clients: %d)"),
			*NewClient->GetDescription(), Clients.Num());
	}

	return bAcceptedAny;
}

void FUEOCTCPServer::CloseClient(int32 Index)
{
	if (!Clients.IsValidIndex(Index))
	{
		return;
	}

	TSharedPtr<FClientConnection> Client = Clients[Index];
	Clients.RemoveAt(Index);

	if (Client.IsValid() && Client->Socket)
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (SocketSubsystem)
		{
			Client->Socket->Close();
			SocketSubsystem->DestroySocket(Client->Socket);
		}
		Client->Socket = nullptr;
	}

	bClientConnected.AtomicSet(Clients.Num() > 0);
}

void FUEOCTCPServer::DisconnectClient()
{
	for (int32 ClientIndex = Clients.Num() - 1; ClientIndex >= 0; --ClientIndex)
	{
		CloseClient(ClientIndex);
	}
	bClientConnected.AtomicSet(false);
}

void FUEOCTCPServer::DestroyListenerSocket()
{
	if (ListenerSocket)
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (SocketSubsystem)
		{
			ListenerSocket->Close();
			SocketSubsystem->DestroySocket(ListenerSocket);
		}
		ListenerSocket = nullptr;
		BoundPort = 0;
	}
}

/*
 * Message framing protocol (must match MCP server TypeScript implementation):
 *   [4 bytes: big-endian uint32 length N] [N bytes: UTF-8 JSON body]
 *
 * ReadMessage accumulates data in ReceiveBuffer across calls. Returns true
 * with empty OutJson when a partial message is buffered (not an error).
 * Returns false on protocol violations or socket errors.
 */
bool FUEOCTCPServer::ReadMessages(FClientConnection& Client, TArray<FString>& OutMessages)
{
	if (!Client.Socket)
	{
		return false;
	}

	uint8 TempBuffer[ReadChunkSize];
	int32 BytesRead = 0;

	while (Client.Socket->Recv(TempBuffer, ReadChunkSize, BytesRead, ESocketReceiveFlags::None))
	{
		if (BytesRead <= 0)
		{
			break;
		}

		Client.ReceiveBuffer.Append(TempBuffer, BytesRead);

		if (Client.ReceiveBuffer.Num() > MaxMessageSize + 4)
		{
			UE_LOG(LogUEOCTCPServer, Error,
				TEXT("Receive buffer exceeded max message size (%d bytes). Disconnecting client."),
				MaxMessageSize);
			return false;
		}
	}

	while (Client.ReceiveBuffer.Num() >= 4)
	{
		int32 MessageLength = 0;
		if (!ParseLengthPrefix(Client.ReceiveBuffer.GetData(), MessageLength))
		{
			return false;
		}

		if (MessageLength <= 0)
		{
			UE_LOG(LogUEOCTCPServer, Warning, TEXT("Received message with zero or negative length: %d"), MessageLength);
			return false;
		}

		if (MessageLength > MaxMessageSize)
		{
			UE_LOG(LogUEOCTCPServer, Error,
				TEXT("Message length %d exceeds max allowed size %d. Rejecting."),
				MessageLength, MaxMessageSize);
			return false;
		}

		const int32 TotalRequired = 4 + MessageLength;
		if (Client.ReceiveBuffer.Num() < TotalRequired)
		{
			break;
		}

		FUTF8ToTCHAR Converter(
			reinterpret_cast<const ANSICHAR*>(Client.ReceiveBuffer.GetData() + 4),
			MessageLength
		);
		FString Json(Converter.Length(), Converter.Get());
		Client.ReceiveBuffer.RemoveAt(0, TotalRequired, false);

		if (Json.IsEmpty())
		{
			UE_LOG(LogUEOCTCPServer, Warning, TEXT("Received empty JSON message"));
			return false;
		}

		UE_LOG(LogUEOCTCPServer, Verbose, TEXT("Received message (%d bytes): %s"),
			MessageLength, *Json.Left(200));

		OutMessages.Add(MoveTemp(Json));
	}

	return true;
}

bool FUEOCTCPServer::WriteMessage(FClientConnection& Client, const FString& Json)
{
	if (!Client.Socket)
	{
		return false;
	}

	FTCHARToUTF8 Converter(*Json);
	const int32 JsonLength = Converter.Length();

	if (JsonLength <= 0)
	{
		UE_LOG(LogUEOCTCPServer, Warning, TEXT("Attempted to send empty message"));
		return false;
	}

	if (JsonLength > MaxMessageSize)
	{
		UE_LOG(LogUEOCTCPServer, Error,
			TEXT("Outgoing message too large (%d bytes, max %d)"), JsonLength, MaxMessageSize);
		return false;
	}

	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(4 + JsonLength);

	// 4-byte big-endian uint32 length prefix per protocol spec
	Buffer[0] = static_cast<uint8>((JsonLength >> 24) & 0xFF);
	Buffer[1] = static_cast<uint8>((JsonLength >> 16) & 0xFF);
	Buffer[2] = static_cast<uint8>((JsonLength >> 8) & 0xFF);
	Buffer[3] = static_cast<uint8>(JsonLength & 0xFF);

	FMemory::Memcpy(Buffer.GetData() + 4, Converter.Get(), JsonLength);

	int32 TotalSent = 0;
	const int32 TotalToSend = Buffer.Num();

	while (TotalSent < TotalToSend)
	{
		int32 BytesSent = 0;
		bool bSendOk = Client.Socket->Send(
			Buffer.GetData() + TotalSent,
			TotalToSend - TotalSent,
			BytesSent
		);

		if (!bSendOk || BytesSent <= 0)
		{
			UE_LOG(LogUEOCTCPServer, Warning,
				TEXT("Send failed at %d/%d bytes"), TotalSent, TotalToSend);
			return false;
		}

		TotalSent += BytesSent;
	}

	UE_LOG(LogUEOCTCPServer, Verbose, TEXT("Sent message (%d bytes): %s"),
		JsonLength, *Json.Left(200));

	return true;
}

bool FUEOCTCPServer::ParseLengthPrefix(const uint8* Data, int32& OutLength) const
{
	// Big-endian uint32: [MSB][byte2][byte1][LSB]
	const uint32 RawLength =
		(static_cast<uint32>(Data[0]) << 24) |
		(static_cast<uint32>(Data[1]) << 16) |
		(static_cast<uint32>(Data[2]) << 8) |
		(static_cast<uint32>(Data[3]));

	OutLength = static_cast<int32>(RawLength);
	return true;
}

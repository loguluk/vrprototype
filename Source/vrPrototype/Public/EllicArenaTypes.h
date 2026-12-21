#pragma once

#include "CoreMinimal.h"
#include "EllicArenaTypes.generated.h"

UENUM(BlueprintType)
enum class EEllicSide : uint8
{
	None,
	Sharks,
	Robots
};

UENUM(BlueprintType)
enum class EEllicArenaPhase : uint8
{
	WaitingForPlayers,
	SideSelect,
	Playing,
	Finished
};

UENUM(BlueprintType)
enum class EEllicWandererKind : uint8
{
	Shark,
	Robot,
	Creeper
};

UENUM(BlueprintType)
enum class EEllicFxStyle : uint8
{
	Tinsel,
	Firework
};

namespace EllicArenaConst
{
	inline constexpr float ArenaRadius = 1000.0f;      // 20 m diameter
	inline constexpr float RoamRadius = 1300.0f;       // mobs may run 3 m outside the ring
	inline constexpr float SpawnRadius = 950.0f;       // respawn inside the ring
	inline constexpr float GiftBottomZ = 300.0f;       // gift lower edge, cm above the floor
	inline constexpr float GiftHangTopZ = 650.0f;      // virtual ceiling truss height
	inline constexpr float MatchDuration = 300.0f;     // 5 minutes
	inline constexpr float RespawnDelay = 2.5f;        // seconds after explosion
	inline constexpr float ProjectileMaxDistance = 4000.0f;
	inline constexpr float ProjectileMaxLifetime = 6.0f;
	inline constexpr int32 MobPoints = 2;
	inline constexpr int32 CreeperPoints = 1;
	inline constexpr int32 MobsPerSide = 1;
	inline constexpr int32 CreeperCount = 3;
	inline constexpr int32 GiftCount = 10;

	inline FVector DefaultCenter()
	{
		return FVector(500.0f, 0.0f, 0.0f);
	}
}

namespace EllicArena
{
	inline FString SideName(EEllicSide Side)
	{
		switch (Side)
		{
		case EEllicSide::Sharks: return TEXT("Акулы");
		case EEllicSide::Robots: return TEXT("Роботы");
		default: return TEXT("—");
		}
	}

	inline FLinearColor SideColor(EEllicSide Side)
	{
		switch (Side)
		{
		case EEllicSide::Sharks: return FLinearColor(0.10f, 0.55f, 1.0f, 1.0f);
		case EEllicSide::Robots: return FLinearColor(1.0f, 0.22f, 0.18f, 1.0f);
		default: return FLinearColor(1.0f, 0.78f, 0.16f, 1.0f);
		}
	}
}

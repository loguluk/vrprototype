#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UTexture2D;

namespace EllicArenaStyle
{
	/** Creates a bright unlit colour material instance from /Game/Ellic/Materials/M_EllicUnlitColor. */
	VRPROTOTYPE_API UMaterialInstanceDynamic* MakeColorMID(UObject* Outer, const FLinearColor& Color);

	VRPROTOTYPE_API UStaticMesh* CubeMesh();
	VRPROTOTYPE_API UStaticMesh* SphereMesh();
	VRPROTOTYPE_API UStaticMesh* CylinderMesh();
	VRPROTOTYPE_API UStaticMesh* ConeMesh();

	VRPROTOTYPE_API void SegmentSphere(const FVector& A, const FVector& B, const FVector& Center, float Radius, bool& bHit, float& OutT);
}

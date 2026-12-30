#include "EllicArenaStyle.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"

namespace
{
	TWeakObjectPtr<UMaterialInterface> GCachedColorBase;
	TWeakObjectPtr<UMaterialInterface> GCachedTextureBase;
}

namespace EllicArenaStyle
{
	void ResetMaterialCache()
	{
		GCachedColorBase.Reset();
		GCachedTextureBase.Reset();
	}

	UMaterialInstanceDynamic* MakeColorMID(UObject* Outer, const FLinearColor& Color)
	{
		if (!GCachedColorBase.IsValid())
		{
			UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Ellic/Materials/M_EllicUnlitColor.M_EllicUnlitColor"));
			if (!Base)
			{
				Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"));
			}
			GCachedColorBase = Base;
		}
		if (!GCachedColorBase.IsValid())
		{
			return nullptr;
		}
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(GCachedColorBase.Get(), Outer);
		if (MID)
		{
			MID->SetVectorParameterValue(FName(TEXT("Color")), Color);
		}
		return MID;
	}

	UMaterialInstanceDynamic* MakeTextureMID(UObject* Outer, UTexture2D* Texture)
	{
		if (!Texture)
		{
			return nullptr;
		}
		if (!GCachedTextureBase.IsValid())
		{
			// Never fall back to M_EllicUnlitColor here: it has no "Tex" parameter and its default
			// Color is white, which used to make textured models look white/untextured.
			UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/ELLIC/Materials/M_EllicUnlitTexture.M_EllicUnlitTexture"));
			if (!Base)
			{
				UE_LOG(LogTemp, Warning, TEXT("EllicArenaStyle: failed to load /Game/ELLIC/Materials/M_EllicUnlitTexture"));
			}
			GCachedTextureBase = Base;
		}
		if (!GCachedTextureBase.IsValid())
		{
			return nullptr;
		}
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(GCachedTextureBase.Get(), Outer);
		if (MID)
		{
			MID->SetTextureParameterValue(FName(TEXT("Tex")), Texture);
		}
		return MID;
	}

	UStaticMesh* CubeMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Mesh;
		if (!Mesh.IsValid())
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		}
		return Mesh.Get();
	}

	UStaticMesh* SphereMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Mesh;
		if (!Mesh.IsValid())
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		}
		return Mesh.Get();
	}

	UStaticMesh* CylinderMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Mesh;
		if (!Mesh.IsValid())
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		}
		return Mesh.Get();
	}

	UStaticMesh* ConeMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Mesh;
		if (!Mesh.IsValid())
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
		}
		return Mesh.Get();
	}

	void SegmentSphere(const FVector& A, const FVector& B, const FVector& Center, float Radius, bool& bHit, float& OutT)
	{
		bHit = false;
		OutT = 0.0f;
		const FVector D = B - A;
		const FVector M = A - Center;
		const float A2 = FVector::DotProduct(D, D);
		if (A2 < KINDA_SMALL_NUMBER)
		{
			if (M.SizeSquared() <= Radius * Radius)
			{
				bHit = true;
				OutT = 0.0f;
			}
			return;
		}
		const float B2 = FVector::DotProduct(M, D);
		const float C = FVector::DotProduct(M, M) - Radius * Radius;
		if (C <= 0.0f)
		{
			bHit = true;
			OutT = 0.0f;
			return;
		}
		const float Disc = B2 * B2 - A2 * C;
		if (Disc < 0.0f)
		{
			return;
		}
		const float SqrtDisc = FMath::Sqrt(Disc);
		const float T1 = (-B2 - SqrtDisc) / A2;
		const float T2 = (-B2 + SqrtDisc) / A2;
		if (T1 >= 0.0f && T1 <= 1.0f)
		{
			bHit = true;
			OutT = T1;
		}
		else if (T2 >= 0.0f && T2 <= 1.0f)
		{
			bHit = true;
			OutT = T2;
		}
	}
}

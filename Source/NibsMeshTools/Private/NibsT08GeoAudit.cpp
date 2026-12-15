#include "NibsT08GeoAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Modules/ModuleManager.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/MultiSizeIndexContainer.h"
#include "SkeletalMeshAttributes.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshAttributes.h"

namespace
{
	FString VecKey(const FVector3f& V, float Scale)
	{
		return FString::Printf(TEXT("%d_%d_%d"),
			FMath::RoundToInt(V.X * Scale), FMath::RoundToInt(V.Y * Scale), FMath::RoundToInt(V.Z * Scale));
	}

	FString ColorKey(const FVector4f& C)
	{
		return FString::Printf(TEXT("%d_%d_%d"),
			FMath::RoundToInt(FMath::Clamp(C.X, 0.f, 1.f) * 255.f),
			FMath::RoundToInt(FMath::Clamp(C.Y, 0.f, 1.f) * 255.f),
			FMath::RoundToInt(FMath::Clamp(C.Z, 0.f, 1.f) * 255.f));
	}

	FString ColorKey8(const FColor& C)
	{
		return FString::Printf(TEXT("%d_%d_%d"), C.R, C.G, C.B);
	}

	TSharedRef<FJsonObject> MakeStats(
		const TArray<FString>& NormalKeys,
		const TArray<float>& CornerFaceDots,
		const TArray<FString>& ColorKeys,
		const TArray<float>& ColorChannelMin,
		const TArray<float>& ColorChannelMax,
		const TArray<double>& ColorChannelSum,
		int32 ColorCount)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();

		TSet<FString> UniqueNormals;
		for (const FString& K : NormalKeys)
		{
			UniqueNormals.Add(K);
		}
		Obj->SetNumberField(TEXT("normal_samples"), NormalKeys.Num());
		Obj->SetNumberField(TEXT("unique_normals"), UniqueNormals.Num());

		if (CornerFaceDots.Num() > 0)
		{
			int32 Hard = 0;
			double SumAngle = 0.0;
			float MaxAngle = 0.f;
			for (const float D : CornerFaceDots)
			{
				const float Clamped = FMath::Clamp(D, -1.f, 1.f);
				const float Angle = FMath::RadiansToDegrees(FMath::Acos(Clamped));
				SumAngle += Angle;
				MaxAngle = FMath::Max(MaxAngle, Angle);
				if (D > 0.99985f)
				{
					++Hard;
				}
			}
			Obj->SetNumberField(TEXT("corners_checked"), CornerFaceDots.Num());
			Obj->SetNumberField(TEXT("faceted_corners"), Hard);
			Obj->SetNumberField(TEXT("faceted_percent"), 100.0 * Hard / CornerFaceDots.Num());
			Obj->SetNumberField(TEXT("mean_angle_to_face"), SumAngle / CornerFaceDots.Num());
			Obj->SetNumberField(TEXT("max_angle_to_face"), MaxAngle);
		}

		TSet<FString> UniqueColors;
		int32 White = 0;
		for (const FString& K : ColorKeys)
		{
			UniqueColors.Add(K);
			if (K == TEXT("255_255_255"))
			{
				++White;
			}
		}
		Obj->SetNumberField(TEXT("color_samples"), ColorKeys.Num());
		Obj->SetNumberField(TEXT("unique_colors"), UniqueColors.Num());
		Obj->SetNumberField(TEXT("white_colors"), White);
		if (ColorCount > 0 && ColorChannelMin.Num() >= 3)
		{
			Obj->SetNumberField(TEXT("color_min_r"), ColorChannelMin[0]);
			Obj->SetNumberField(TEXT("color_min_g"), ColorChannelMin[1]);
			Obj->SetNumberField(TEXT("color_min_b"), ColorChannelMin[2]);
			Obj->SetNumberField(TEXT("color_max_r"), ColorChannelMax[0]);
			Obj->SetNumberField(TEXT("color_max_g"), ColorChannelMax[1]);
			Obj->SetNumberField(TEXT("color_max_b"), ColorChannelMax[2]);
			Obj->SetNumberField(TEXT("color_avg_r"), ColorChannelSum[0] / ColorCount);
			Obj->SetNumberField(TEXT("color_avg_g"), ColorChannelSum[1] / ColorCount);
			Obj->SetNumberField(TEXT("color_avg_b"), ColorChannelSum[2] / ColorCount);
		}
		return Obj;
	}

	TSharedRef<FJsonObject> AuditOne(USkeletalMesh* Mesh, const FString& AssetPath)
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("asset"), AssetPath);
		Root->SetNumberField(TEXT("lods"), Mesh->GetLODNum());

		// ---- 网格描述 ----
		if (FMeshDescription* MD = Mesh->GetMeshDescription(0))
		{
			FSkeletalMeshAttributes SAtt(*MD);
			SAtt.Register();
			FStaticMeshAttributes SAttrs(*MD);

			TSharedRef<FJsonObject> MDObj = MakeShared<FJsonObject>();
			MDObj->SetNumberField(TEXT("vertices"), MD->Vertices().Num());
			MDObj->SetNumberField(TEXT("vertex_instances"), MD->VertexInstances().Num());
			MDObj->SetNumberField(TEXT("triangles"), MD->Triangles().Num());
			MDObj->SetNumberField(TEXT("polygons"), MD->Polygons().Num());
			MDObj->SetNumberField(TEXT("polygon_groups"), MD->PolygonGroups().Num());

			TVertexInstanceAttributesConstRef<FVector3f> Normals = SAtt.GetVertexInstanceNormals();
			TVertexInstanceAttributesConstRef<FVector4f> Colors = SAtt.GetVertexInstanceColors();
			TVertexInstanceAttributesConstRef<FVector2f> UVs = SAtt.GetVertexInstanceUVs();

			TArray<FString> NormalKeys;
			TArray<float> Dots;
			NormalKeys.Reserve(MD->VertexInstances().Num());
			Dots.Reserve(MD->Triangles().Num() * 3);

			if (Normals.IsValid() && UVs.IsValid())
			{
				const int32 UVChannels = UVs.GetNumChannels();
				for (const FVertexInstanceID IID : MD->VertexInstances().GetElementIDs())
				{
					NormalKeys.Add(VecKey(Normals.Get(IID), 100.f));
				}
				for (const FTriangleID TID : MD->Triangles().GetElementIDs())
				{
					const TArrayView<const FVertexInstanceID> Inst = MD->GetTriangleVertexInstances(TID);
					if (Inst.Num() < 3)
					{
						continue;
					}
					const FVector3f P0 = SAttrs.GetVertexPositions()[MD->GetVertexInstanceVertex(Inst[0])];
					const FVector3f P1 = SAttrs.GetVertexPositions()[MD->GetVertexInstanceVertex(Inst[1])];
					const FVector3f P2 = SAttrs.GetVertexPositions()[MD->GetVertexInstanceVertex(Inst[2])];
					const FVector3f Face = FVector3f::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
					if (Face.IsNearlyZero())
					{
						continue;
					}
					for (int32 C = 0; C < 3; ++C)
					{
						Dots.Add(FVector3f::DotProduct(Normals.Get(Inst[C]).GetSafeNormal(), Face));
					}
				}
				MDObj->SetNumberField(TEXT("uv_channels"), UVChannels);
			}

			TArray<FString> ColorKeys;
			TArray<float> CMin = { 2.f, 2.f, 2.f };
			TArray<float> CMax = { -1.f, -1.f, -1.f };
			TArray<double> CSum = { 0.0, 0.0, 0.0 };
			int32 ColorCount = 0;
			if (Colors.IsValid())
			{
				for (const FVertexInstanceID IID : MD->VertexInstances().GetElementIDs())
				{
					const FVector4f C = Colors.Get(IID);
					ColorKeys.Add(ColorKey(C));
					CMin[0] = FMath::Min(CMin[0], C.X); CMin[1] = FMath::Min(CMin[1], C.Y); CMin[2] = FMath::Min(CMin[2], C.Z);
					CMax[0] = FMath::Max(CMax[0], C.X); CMax[1] = FMath::Max(CMax[1], C.Y); CMax[2] = FMath::Max(CMax[2], C.Z);
					CSum[0] += C.X; CSum[1] += C.Y; CSum[2] += C.Z;
					++ColorCount;
				}
			}

			MDObj->SetObjectField(TEXT("stats"), MakeStats(NormalKeys, Dots, ColorKeys, CMin, CMax, CSum, ColorCount));
			Root->SetObjectField(TEXT("mesh_description"), MDObj);
		}

		// ---- 渲染数据 ----
		const FSkeletalMeshRenderData* RD = Mesh->GetResourceForRendering();
		if (RD && RD->LODRenderData.IsValidIndex(0))
		{
			const FSkeletalMeshLODRenderData& LOD = RD->LODRenderData[0];
			TSharedRef<FJsonObject> RObj = MakeShared<FJsonObject>();
			const int32 NumVerts = LOD.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices();
			RObj->SetNumberField(TEXT("vertices"), NumVerts);
			RObj->SetNumberField(TEXT("sections"), LOD.RenderSections.Num());
			RObj->SetNumberField(TEXT("indices"), LOD.MultiSizeIndexContainer.GetIndexBuffer() ? LOD.MultiSizeIndexContainer.GetIndexBuffer()->Num() : 0);
			RObj->SetBoolField(TEXT("high_precision_tangents"), LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis());
			RObj->SetBoolField(TEXT("high_precision_uvs"), LOD.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs());

			TArray<FString> NormalKeys;
			TArray<float> Dots;
			NormalKeys.Reserve(NumVerts);
			for (int32 V = 0; V < NumVerts; ++V)
			{
				const FVector4f N = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(V);
				NormalKeys.Add(VecKey(FVector3f(N.X, N.Y, N.Z), 100.f));
			}
			const FRawStaticIndexBuffer16or32Interface* IB = LOD.MultiSizeIndexContainer.GetIndexBuffer();
			if (IB && NumVerts > 0)
			{
				for (int32 IndexPos = 0; IndexPos + 2 < IB->Num(); IndexPos += 3)
				{
					const uint32 I0 = IB->Get(IndexPos), I1 = IB->Get(IndexPos + 1), I2 = IB->Get(IndexPos + 2);
					if (static_cast<int32>(I0) >= NumVerts || static_cast<int32>(I1) >= NumVerts || static_cast<int32>(I2) >= NumVerts)
					{
						continue;
					}
					const FVector3f P0 = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(I0);
					const FVector3f P1 = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(I1);
					const FVector3f P2 = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(I2);
					const FVector3f Face = FVector3f::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
					if (Face.IsNearlyZero())
					{
						continue;
					}
					for (uint32 I : { I0, I1, I2 })
					{
						const FVector4f N = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(I);
						Dots.Add(FVector3f::DotProduct(FVector3f(N.X, N.Y, N.Z).GetSafeNormal(), Face));
					}
				}
			}

			TArray<FString> ColorKeys;
			TArray<float> CMin = { 2.f, 2.f, 2.f };
			TArray<float> CMax = { -1.f, -1.f, -1.f };
			TArray<double> CSum = { 0.0, 0.0, 0.0 };
			int32 ColorCount = 0;
			const FColorVertexBuffer& CB = LOD.StaticVertexBuffers.ColorVertexBuffer;
			RObj->SetNumberField(TEXT("color_buffer_vertices"), CB.GetNumVertices());
			if (CB.GetNumVertices() > 0)
			{
				for (int32 V = 0; V < static_cast<int32>(CB.GetNumVertices()); ++V)
				{
					const FColor C = CB.VertexColor(V);
					ColorKeys.Add(ColorKey8(C));
					const float R = C.R / 255.f, G = C.G / 255.f, B = C.B / 255.f;
					CMin[0] = FMath::Min(CMin[0], R); CMin[1] = FMath::Min(CMin[1], G); CMin[2] = FMath::Min(CMin[2], B);
					CMax[0] = FMath::Max(CMax[0], R); CMax[1] = FMath::Max(CMax[1], G); CMax[2] = FMath::Max(CMax[2], B);
					CSum[0] += R; CSum[1] += G; CSum[2] += B;
					++ColorCount;
				}
			}
			RObj->SetObjectField(TEXT("stats"), MakeStats(NormalKeys, Dots, ColorKeys, CMin, CMax, CSum, ColorCount));
			Root->SetObjectField(TEXT("render"), RObj);
		}
		return Root;
	}
}

FString UNibsT08GeoAuditLibrary::AuditMesh(const FString& AssetPath)
{
	USkeletalMesh* Mesh = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPath));
	if (!Mesh)
	{
		return FString::Printf(TEXT("{\"error\":\"not a skeletal mesh: %s\"}"), *AssetPath);
	}
	TSharedRef<FJsonObject> Root = AuditOne(Mesh, AssetPath);
	FString Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	return Out;
}

namespace
{
	FString PosKey(const FVector3f& P)
	{
		return FString::Printf(TEXT("%d_%d_%d"),
			FMath::RoundToInt(P.X * 100.f), FMath::RoundToInt(P.Y * 100.f), FMath::RoundToInt(P.Z * 100.f));
	}

	struct FPosNormals
	{
		TMap<FString, TArray<FVector3f>> Map;
	};

	// 从渲染数据收集 位置 -> 法线列表
	void CollectRender(USkeletalMesh* Mesh, FPosNormals& Out, int32& OutVertices)
	{
		OutVertices = 0;
		const FSkeletalMeshRenderData* RD = Mesh ? Mesh->GetResourceForRendering() : nullptr;
		if (!RD || !RD->LODRenderData.IsValidIndex(0))
		{
			return;
		}
		const FSkeletalMeshLODRenderData& LOD = RD->LODRenderData[0];
		const int32 NumVerts = LOD.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices();
		OutVertices = NumVerts;
		for (int32 V = 0; V < NumVerts; ++V)
		{
			const FVector3f P = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(V);
			const FVector4f N = LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(V);
			Out.Map.FindOrAdd(PosKey(P)).Add(FVector3f(N.X, N.Y, N.Z).GetSafeNormal());
		}
	}

	// 从网格描述收集 位置 -> 角点法线列表
	void CollectMD(USkeletalMesh* Mesh, FPosNormals& Out, int32& OutInstances)
	{
		OutInstances = 0;
		FMeshDescription* MD = Mesh ? Mesh->GetMeshDescription(0) : nullptr;
		if (!MD)
		{
			return;
		}
		FStaticMeshAttributes SA(*MD);
		const TVertexAttributesConstRef<FVector3f> Pos = SA.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector3f> Nrm = SA.GetVertexInstanceNormals();
		if (!Pos.IsValid() || !Nrm.IsValid())
		{
			return;
		}
		for (const FVertexInstanceID IID : MD->VertexInstances().GetElementIDs())
		{
			const FVertexID VID = MD->GetVertexInstanceVertex(IID);
			if (!MD->IsVertexValid(VID))
			{
				continue;
			}
			++OutInstances;
			Out.Map.FindOrAdd(PosKey(Pos[VID])).Add(Nrm.Get(IID).GetSafeNormal());
		}
	}

	TSharedRef<FJsonObject> CompareMaps(const FPosNormals& A, const FPosNormals& B, int32 CountA, int32 CountB)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("a_samples"), CountA);
		Obj->SetNumberField(TEXT("b_samples"), CountB);
		int32 Matched = 0;
		int32 Missing = 0;
		int32 Over5 = 0;
		double SumAngle = 0.0;
		double MaxAngle = 0.0;
		for (const TPair<FString, TArray<FVector3f>>& Pair : A.Map)
		{
			const TArray<FVector3f>* CandidateNormals = B.Map.Find(Pair.Key);
			if (!CandidateNormals)
			{
				Missing += Pair.Value.Num();
				continue;
			}
			for (const FVector3f& NA : Pair.Value)
			{
				float BestAngle = 180.f;
				for (const FVector3f& NB : *CandidateNormals)
				{
					const float D = FMath::Clamp(FVector3f::DotProduct(NA, NB), -1.f, 1.f);
					const float Angle = FMath::RadiansToDegrees(FMath::Acos(D));
					if (Angle < BestAngle)
					{
						BestAngle = Angle;
					}
				}
				++Matched;
				SumAngle += BestAngle;
				MaxAngle = FMath::Max(MaxAngle, static_cast<double>(BestAngle));
				if (BestAngle > 5.f)
				{
					++Over5;
				}
			}
		}
		Obj->SetNumberField(TEXT("matched"), Matched);
		Obj->SetNumberField(TEXT("unmatched_positions_samples"), Missing);
		Obj->SetNumberField(TEXT("mean_angle_diff"), Matched > 0 ? SumAngle / Matched : 0.0);
		Obj->SetNumberField(TEXT("max_angle_diff"), MaxAngle);
		Obj->SetNumberField(TEXT("samples_over_5deg"), Over5);
		Obj->SetNumberField(TEXT("samples_within_5deg_percent"), Matched > 0 ? 100.0 * (Matched - Over5) / Matched : 0.0);
		return Obj;
	}

	TSharedRef<FJsonObject> CompareRenderByDistance(USkeletalMesh* MeshA, USkeletalMesh* MeshB)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		const FSkeletalMeshRenderData* RDA = MeshA ? MeshA->GetResourceForRendering() : nullptr;
		const FSkeletalMeshRenderData* RDB = MeshB ? MeshB->GetResourceForRendering() : nullptr;
		if (!RDA || !RDB || !RDA->LODRenderData.IsValidIndex(0) || !RDB->LODRenderData.IsValidIndex(0))
		{
			Obj->SetStringField(TEXT("error"), TEXT("no render data"));
			return Obj;
		}
		const FSkeletalMeshLODRenderData& LA = RDA->LODRenderData[0];
		const FSkeletalMeshLODRenderData& LB = RDB->LODRenderData[0];
		const int32 NA = LA.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices();
		const int32 NB = LB.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices();

		// B 顶点按 1cm 网格分桶
		TMap<FIntVector, TArray<int32>> Grid;
		for (int32 V = 0; V < NB; ++V)
		{
			const FVector3f P = LB.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(V);
			const FIntVector Cell(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
			Grid.FindOrAdd(Cell).Add(V);
		}

		int32 Matched = 0, Missing = 0, Over5 = 0;
		double SumAngle = 0.0, MaxAngle = 0.0;
		for (int32 V = 0; V < NA; ++V)
		{
			const FVector3f PA = LA.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(V);
			const FVector4f NA4 = LA.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(V);
			const FVector3f NormalA = FVector3f(NA4.X, NA4.Y, NA4.Z).GetSafeNormal();
			const FIntVector Cell(FMath::FloorToInt(PA.X), FMath::FloorToInt(PA.Y), FMath::FloorToInt(PA.Z));
			const float Tolerance2 = 0.01f; // 0.1cm 内视为同一位置
			float BestAngle = 180.f;
			bool bFound = false;
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DZ = -1; DZ <= 1; ++DZ)
					{
						const TArray<int32>* Bucket = Grid.Find(FIntVector(Cell.X + DX, Cell.Y + DY, Cell.Z + DZ));
						if (!Bucket)
						{
							continue;
						}
						for (const int32 VB : *Bucket)
						{
							const FVector3f PB = LB.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VB);
							if (FVector3f::DistSquared(PA, PB) > Tolerance2)
							{
								continue;
							}
							const FVector4f NB4 = LB.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(VB);
							const FVector3f NormalB = FVector3f(NB4.X, NB4.Y, NB4.Z).GetSafeNormal();
							const float Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector3f::DotProduct(NormalA, NormalB), -1.f, 1.f)));
							if (!bFound || Angle < BestAngle)
							{
								BestAngle = Angle;
								bFound = true;
							}
						}
					}
				}
			}
			if (!bFound)
			{
				++Missing;
				continue;
			}
			++Matched;
			SumAngle += BestAngle;
			MaxAngle = FMath::Max(MaxAngle, static_cast<double>(BestAngle));
			if (BestAngle > 5.f)
			{
				++Over5;
			}
		}
		Obj->SetNumberField(TEXT("a_samples"), NA);
		Obj->SetNumberField(TEXT("b_samples"), NB);
		Obj->SetNumberField(TEXT("matched"), Matched);
		Obj->SetNumberField(TEXT("unmatched_positions_samples"), Missing);
		Obj->SetNumberField(TEXT("mean_angle_diff"), Matched > 0 ? SumAngle / Matched : 0.0);
		Obj->SetNumberField(TEXT("max_angle_diff"), MaxAngle);
		Obj->SetNumberField(TEXT("samples_over_5deg"), Over5);
		Obj->SetNumberField(TEXT("samples_within_5deg_percent"), Matched > 0 ? 100.0 * (Matched - Over5) / Matched : 0.0);
		return Obj;
	}
}

FString UNibsT08GeoAuditLibrary::CompareRenderNormals(const FString& AssetPathA, const FString& AssetPathB)
{
	USkeletalMesh* MeshA = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPathA));
	USkeletalMesh* MeshB = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPathB));
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("a"), AssetPathA);
	Root->SetStringField(TEXT("b"), AssetPathB);
	if (!MeshA || !MeshB)
	{
		Root->SetStringField(TEXT("error"), TEXT("load failed"));
	}
	else
	{
		FPosNormals MA, MB;
		int32 IA = 0, IB = 0;
		CollectMD(MeshA, MA, IA);
		CollectMD(MeshB, MB, IB);
		Root->SetObjectField(TEXT("render"), CompareRenderByDistance(MeshA, MeshB));
		Root->SetObjectField(TEXT("mesh_description"), CompareMaps(MA, MB, IA, IB));
	}
	FString Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	return Out;
}

FString UNibsT08GeoAuditLibrary::AuditContentPath(const FString& RootPath)
{
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.bRecursivePaths = true;
	Filter.PackagePaths.Add(FName(*RootPath));
	Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
	TArray<FAssetData> Assets;
	AssetRegistry.GetAssets(Filter, Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B)
	{
		return A.AssetName.ToString() < B.AssetName.ToString();
	});

	TArray<TSharedPtr<FJsonValue>> Items;
	for (const FAssetData& Data : Assets)
	{
		USkeletalMesh* Mesh = Cast<USkeletalMesh>(Data.GetAsset());
		if (!Mesh)
		{
			continue;
		}
		Items.Add(MakeShared<FJsonValueObject>(AuditOne(Mesh, Data.GetObjectPathString())));
	}
	FString Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Items, Writer);
	return Out;
}

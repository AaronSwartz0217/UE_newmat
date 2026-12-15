#include "NibsT08Unwrap.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Factories/MaterialFactoryNew.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IAssetTools.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "JsonObjectConverter.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NibsT08Internal.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkinnedAssetCompiler.h"
#include "StaticMeshAttributes.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "XAtlasWrapper.h"

DEFINE_LOG_CATEGORY_STATIC(LogNibsT08Unwrap, Log, All);

using namespace NibsT08;

namespace
{
	const TCHAR* BakedTexturePrefix = TEXT("T_Baked_");
	const TCHAR* BakedMaterialPrefix = TEXT("M_T08_Baked_");
	const TCHAR* BakedTextureParamName = TEXT("BakedTex");

	FString GetBakeReportDirInternal()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NibsT08"), TEXT("BakeReports"));
	}

	FString NormalizeRoot(const FString& In)
	{
		FString Root = In.TrimStartAndEnd();
		while (Root.EndsWith(TEXT("/")))
		{
			Root.RemoveFromEnd(TEXT("/"));
		}
		return Root;
	}

	bool IsUnderRoot(const FString& Path, const FString& Root)
	{
		return !Root.IsEmpty()
			&& (Path.Equals(Root, ESearchCase::IgnoreCase) || Path.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase));
	}

	FString SanitizeName(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR Ch : In)
		{
			Out.AppendChar((FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-')) ? Ch : TEXT('_'));
		}
		return Out.IsEmpty() ? FString(TEXT("Batch")) : Out;
	}

	FString ObjectPathOf(const FString& Folder, const FString& AssetName)
	{
		return FString::Printf(TEXT("%s/%s.%s"), *Folder, *AssetName, *AssetName);
	}

	// ------------------------------------------------------------------
	// 角点数据：每三角形角点独立（等于 xatlas 的「soup」输入）
	// ------------------------------------------------------------------

	struct FCornerData
	{
		TArray<int32> InstanceValues;
		/** 每角点 -> 按位置去重后的顶点下标（xatlas 的索引用它，岛才能连起来） */
		TArray<int32> VertexIndices;
		TArray<FVector3f> WeldedPositions;
		TArray<FVector2f> OldUVs;
		TArray<FVector2f> NewUVs;
		/** 每角点顶点色（线性），用于把顶点色渐变烘进贴图 */
		TArray<FLinearColor> VertexColors;
		/** 是否存在非白顶点色渐变 */
		bool bHasVertexColorGradient = false;
		int32 NonWhiteColorCorners = 0;
		int32 TriangleCount = 0;

		int32 Num() const { return InstanceValues.Num(); }
	};

	bool GatherCorners(const FMeshDescription& Mesh, FCornerData& OutData, FString& OutFail)
	{
		OutData = FCornerData();

		FStaticMeshConstAttributes Attributes(Mesh);
		const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector4f> VertexColors = Attributes.GetVertexInstanceColors();
		const bool bHasColors = VertexColors.IsValid();
		if (!UVs.IsValid() || UVs.GetNumChannels() < 1)
		{
			OutFail = TEXT("网格描述没有 UV0");
			return false;
		}
		if (!Positions.IsValid())
		{
			OutFail = TEXT("网格描述没有顶点位置");
			return false;
		}

		TArray<FTriangleID> Triangles;
		for (const FTriangleID TriangleID : Mesh.Triangles().GetElementIDs())
		{
			Triangles.Add(TriangleID);
		}
		if (Triangles.Num() == 0)
		{
			OutFail = TEXT("网格描述没有三角形");
			return false;
		}

		OutData.TriangleCount = Triangles.Num();
		const int32 CornerCount = Triangles.Num() * 3;
		OutData.InstanceValues.Reserve(CornerCount);
		OutData.VertexIndices.Reserve(CornerCount);
		OutData.OldUVs.Reserve(CornerCount);

		// 按位置去重：网格描述里的顶点常常是按 UV 缝拆开的，
		// 直接按顶点下标送进 xatlas 会导致每个面各自成岛，这里按位置焊接。
		TMap<FString, int32> WeldMap;
		WeldMap.Reserve(CornerCount);
		auto WeldPosition = [&OutData, &WeldMap](const FVector3f& Position)
		{
			const FString Key = FString::Printf(TEXT("%d_%d_%d"),
				FMath::RoundToInt(Position.X * 100.f),
				FMath::RoundToInt(Position.Y * 100.f),
				FMath::RoundToInt(Position.Z * 100.f));
			if (const int32* Found = WeldMap.Find(Key))
			{
				return *Found;
			}
			const int32 NewIndex = OutData.WeldedPositions.Add(Position);
			WeldMap.Add(Key, NewIndex);
			return NewIndex;
		};

		for (const FTriangleID TriangleID : Triangles)
		{
			const TArrayView<const FVertexInstanceID> Instances = Mesh.GetTriangleVertexInstances(TriangleID);
			if (Instances.Num() < 3)
			{
				OutFail = TEXT("三角形没有 3 个角点");
				return false;
			}
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVertexInstanceID InstanceID = Instances[Corner];
				const FVertexID VertexID = Mesh.GetVertexInstanceVertex(InstanceID);
				if (!Mesh.IsVertexValid(VertexID))
				{
					OutFail = TEXT("三角形角点引用了无效顶点");
					return false;
				}
				OutData.InstanceValues.Add(InstanceID.GetValue());
				OutData.OldUVs.Add(UVs.Get(InstanceID, 0));
				OutData.VertexIndices.Add(WeldPosition(Positions[VertexID]));
				FLinearColor Color(1.f, 1.f, 1.f, 1.f);
				if (bHasColors)
				{
					const FVector4f C = VertexColors.Get(InstanceID);
					Color = FLinearColor(
						FMath::Clamp(C.X, 0.f, 1.f), FMath::Clamp(C.Y, 0.f, 1.f), FMath::Clamp(C.Z, 0.f, 1.f), 1.f);
					if (FMath::Abs(Color.R - 1.f) > 0.004f || FMath::Abs(Color.G - 1.f) > 0.004f || FMath::Abs(Color.B - 1.f) > 0.004f)
					{
						++OutData.NonWhiteColorCorners;
					}
				}
				OutData.VertexColors.Add(Color);
			}
		}

		OutData.NewUVs.Init(FVector2f(EForceInit::ForceInitToZero), CornerCount);
		OutData.bHasVertexColorGradient = OutData.NonWhiteColorCorners > 0;
		return true;
	}

	/** 把顶点色（线性）乘到底色上，再转回 sRGB 8bit；顶点色全白时结果与底色一致 */
	FColor ApplyVertexColor(const FColor& BaseColor, const FLinearColor& VertexColor)
	{
		if (VertexColor.R >= 0.999f && VertexColor.G >= 0.999f && VertexColor.B >= 0.999f)
		{
			return BaseColor;
		}
		const FLinearColor LinearBase = FLinearColor::FromSRGBColor(BaseColor);
		const FLinearColor Modulated(
			FMath::Clamp(LinearBase.R * VertexColor.R, 0.f, 1.f),
			FMath::Clamp(LinearBase.G * VertexColor.G, 0.f, 1.f),
			FMath::Clamp(LinearBase.B * VertexColor.B, 0.f, 1.f),
			1.f);
		return Modulated.ToFColor(true);
	}

	/** 新 UV 空间里按「是否共享同一个 UV 顶点」求连通分量，得到 UV 岛数量 */
	int32 CountUVIslands(const TArray<int32>& UVIndexBuffer, int32 TriangleCount)
	{
		TArray<int32> Parent;
		Parent.SetNum(TriangleCount);
		for (int32 Index = 0; Index < TriangleCount; ++Index)
		{
			Parent[Index] = Index;
		}
		const auto FindRoot = [&Parent](int32 Index)
		{
			while (Parent[Index] != Index)
			{
				Parent[Index] = Parent[Parent[Index]];
				Index = Parent[Index];
			}
			return Index;
		};

		TMap<int32, int32> FirstTriangleByUVVertex;
		FirstTriangleByUVVertex.Reserve(UVIndexBuffer.Num());
		for (int32 Corner = 0; Corner < UVIndexBuffer.Num(); ++Corner)
		{
			const int32 Triangle = Corner / 3;
			const int32 UVVertex = UVIndexBuffer[Corner];
			if (const int32* Found = FirstTriangleByUVVertex.Find(UVVertex))
			{
				const int32 RootA = FindRoot(*Found);
				const int32 RootB = FindRoot(Triangle);
				if (RootA != RootB)
				{
					Parent[RootA] = RootB;
				}
			}
			else
			{
				FirstTriangleByUVVertex.Add(UVVertex, Triangle);
			}
		}

		TSet<int32> Roots;
		for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
		{
			Roots.Add(FindRoot(Triangle));
		}
		return Roots.Num();
	}

	/** xatlas 全量重展开 UV0，结果写进 OutData.NewUVs */
	bool ComputeAtlas(
		FCornerData& InOutData,
		const FNibsT08BakeOptions& Options,
		int32& OutIslands,
		float& OutCoverage,
		FString& OutFail)
	{
		OutIslands = 0;
		OutCoverage = 0.f;

		const int32 CornerCount = InOutData.Num();
		TArray<int32> IndexBuffer = InOutData.VertexIndices;
		if (IndexBuffer.Num() != CornerCount || InOutData.WeldedPositions.Num() == 0)
		{
			OutFail = TEXT("角点索引不完整");
			return false;
		}

		XAtlasWrapper::XAtlasChartOptions ChartOptions;
		ChartOptions.bUseInputMeshUvs = false;
		ChartOptions.bFixWinding = false;
		ChartOptions.MaxIterations = static_cast<uint32_t>(FMath::Max(Options.ChartMaxIterations, 1));
		ChartOptions.MaxCost = FMath::Max(Options.ChartMaxCost, 0.f);
		ChartOptions.NormalDeviationWeight = FMath::Max(Options.ChartNormalDeviationWeight, 0.f);
		ChartOptions.MaxChartArea = FMath::Max(Options.ChartMaxArea, 0.f);

		XAtlasWrapper::XAtlasPackOptions PackOptions;
		PackOptions.Resolution = static_cast<uint32>(FMath::Max(Options.TextureSize, 64));
		PackOptions.Padding = static_cast<uint32>(FMath::Max(Options.Padding, 1));
		PackOptions.TexelsPerUnit = 0.f;
		PackOptions.bBilinear = true;
		PackOptions.bRotateCharts = true;
		PackOptions.bRotateChartsToAxis = true;
		PackOptions.bBruteForce = Options.bBruteForcePack;
		PackOptions.bBlockAlign = Options.bBlockAlignPack;

		TArray<FVector2D> UVVertexBuffer;
		TArray<int32> UVIndexBuffer;
		TArray<int32> VertexRemap;
		XAtlasWrapper::ComputeUVs(
			IndexBuffer,
			InOutData.WeldedPositions,
			ChartOptions,
			PackOptions,
			UVVertexBuffer,
			UVIndexBuffer,
			VertexRemap);

		if (UVIndexBuffer.Num() != IndexBuffer.Num() || UVVertexBuffer.Num() == 0)
		{
			OutFail = FString::Printf(TEXT("xatlas 输出异常：输入 %d 索引，输出 %d 索引 / %d 顶点"),
				IndexBuffer.Num(), UVIndexBuffer.Num(), UVVertexBuffer.Num());
			return false;
		}

		double AreaSum = 0.0;
		for (int32 Corner = 0; Corner < CornerCount; ++Corner)
		{
			const int32 UVVertex = UVIndexBuffer[Corner];
			if (!UVVertexBuffer.IsValidIndex(UVVertex))
			{
				OutFail = TEXT("xatlas 索引越界");
				return false;
			}
			InOutData.NewUVs[Corner] = FVector2f(
				static_cast<float>(UVVertexBuffer[UVVertex].X),
				static_cast<float>(UVVertexBuffer[UVVertex].Y));
		}

		for (int32 Triangle = 0; Triangle < InOutData.TriangleCount; ++Triangle)
		{
			const FVector2f& A = InOutData.NewUVs[Triangle * 3 + 0];
			const FVector2f& B = InOutData.NewUVs[Triangle * 3 + 1];
			const FVector2f& C = InOutData.NewUVs[Triangle * 3 + 2];
			const FVector2f AB = B - A;
			const FVector2f AC = C - A;
			AreaSum += 0.5 * FMath::Abs(static_cast<double>(AB.X) * AC.Y - static_cast<double>(AB.Y) * AC.X);
		}

		OutIslands = CountUVIslands(UVIndexBuffer, InOutData.TriangleCount);
		OutCoverage = static_cast<float>(AreaSum);
		return true;
	}

	// ------------------------------------------------------------------
	// 烘焙：按新 UV 栅格化三角形，颜色来自旧 UV 采样的源贴图
	// ------------------------------------------------------------------

	int32 MaxChannelDelta(const FColor& Left, const FColor& Right)
	{
		return FMath::Max3(
			FMath::Abs(static_cast<int32>(Left.R) - static_cast<int32>(Right.R)),
			FMath::Abs(static_cast<int32>(Left.G) - static_cast<int32>(Right.G)),
			FMath::Abs(static_cast<int32>(Left.B) - static_cast<int32>(Right.B)));
	}

	/** 该面在旧 UV 空间覆盖的纹素面积（用于区分「单纹素面」与「真正有贴图面积的面」） */
	float OldUVTexelArea(const FCornerData& Data, int32 Triangle, float TexelW, float TexelH)
	{
		const int32 Base = Triangle * 3;
		const FVector2f A = Data.OldUVs[Base + 0] * FVector2f(TexelW, TexelH);
		const FVector2f B = Data.OldUVs[Base + 1] * FVector2f(TexelW, TexelH);
		const FVector2f C = Data.OldUVs[Base + 2] * FVector2f(TexelW, TexelH);
		const FVector2f E1 = B - A;
		const FVector2f E2 = C - A;
		return 0.5f * FMath::Abs(E1.X * E2.Y - E1.Y * E2.X);
	}

	/** 2x2 超采样合并：四样本接近 → 线性空间平均（还原真实渐变）；相差大 → 取众数（不凭空造中间色） */
	FColor CombineSubsamples(const FColor& S0, const FColor& S1, const FColor& S2, const FColor& S3)
	{
		const FColor Samples[4] = { S0, S1, S2, S3 };
		int32 MaxDelta = 0;
		for (int32 I = 0; I < 4; ++I)
		{
			for (int32 J = I + 1; J < 4; ++J)
			{
				MaxDelta = FMath::Max(MaxDelta, MaxChannelDelta(Samples[I], Samples[J]));
			}
		}

		if (MaxDelta <= 24)
		{
			FLinearColor Sum(0.f, 0.f, 0.f, 1.f);
			for (int32 I = 0; I < 4; ++I)
			{
				Sum += FLinearColor(Samples[I]);
			}
			Sum /= 4.f;
			FColor Result = Sum.ToFColor(true);
			Result.A = 255;
			return Result;
		}

		int32 BestCount = 0;
		int32 BestIndex = 0;
		for (int32 I = 0; I < 4; ++I)
		{
			int32 Count = 0;
			for (int32 J = 0; J < 4; ++J)
			{
				if (MaxChannelDelta(Samples[I], Samples[J]) <= 8)
				{
					++Count;
				}
			}
			if (Count > BestCount)
			{
				BestCount = Count;
				BestIndex = I;
			}
		}
		return Samples[BestIndex];
	}

	/** NxN 盒式降采样：在高密度栅格图上对每个目标像素做邻域平均，
	 *  效果等价于原贴图被 BC 压缩时块内混色，颜色边界因此出现真实的中间色 */
	void BoxDownsample(const TArray<FColor>& Source, int32 SourceWidth, int32 SourceHeight, int32 Scale, TArray<FColor>& OutPixels)
	{
		const int32 TargetWidth = FMath::Max(1, SourceWidth / Scale);
		const int32 TargetHeight = FMath::Max(1, SourceHeight / Scale);
		OutPixels.Init(FColor(0, 0, 0, 0), TargetWidth * TargetHeight);

		for (int32 Y = 0; Y < TargetHeight; ++Y)
		{
			for (int32 X = 0; X < TargetWidth; ++X)
			{
				FLinearColor Sum(0.f, 0.f, 0.f, 0.f);
				int32 Count = 0;
				int32 MaxDelta = 0;
				TArray<FColor, TInlineAllocator<16>> Samples;
				for (int32 OffsetY = 0; OffsetY < Scale; ++OffsetY)
				{
					for (int32 OffsetX = 0; OffsetX < Scale; ++OffsetX)
					{
						const int32 SourceX = FMath::Clamp(X * Scale + OffsetX, 0, SourceWidth - 1);
						const int32 SourceY = FMath::Clamp(Y * Scale + OffsetY, 0, SourceHeight - 1);
						const FColor& Sample = Source[SourceY * SourceWidth + SourceX];
						if (Sample.A == 0)
						{
							continue;
						}
						Samples.Add(Sample);
						Sum += FLinearColor(Sample);
						++Count;
					}
				}

				if (Count == 0)
				{
					continue;
				}

				// 邻域颜色差异过大说明跨了色块边界或 UV 岛边界：
				// 直接平均会把两个无关颜色混成脏色，这种情况锁到最亮的代表色（等价于压缩把块压成单色）
				for (int32 I = 0; I < Samples.Num(); ++I)
				{
					for (int32 J = I + 1; J < Samples.Num(); ++J)
					{
						MaxDelta = FMath::Max(MaxDelta, MaxChannelDelta(Samples[I], Samples[J]));
					}
				}

				FColor Result;
				if (MaxDelta > 96 && Samples.Num() > 1)
				{
					int32 BestCount = 0;
					FColor BestColor = Samples[0];
					for (int32 I = 0; I < Samples.Num(); ++I)
					{
						int32 MatchCount = 0;
						for (int32 J = 0; J < Samples.Num(); ++J)
						{
							if (MaxChannelDelta(Samples[I], Samples[J]) <= 16)
							{
								++MatchCount;
							}
						}
						if (MatchCount > BestCount)
						{
							BestCount = MatchCount;
							BestColor = Samples[I];
						}
					}
					Result = BestColor;
				}
				else
				{
					Sum /= static_cast<float>(Count);
					Result = Sum.ToFColor(true);
				}
				Result.A = 255;
				OutPixels[Y * TargetWidth + X] = Result;
			}
		}
	}

	/** 色块边界定向平滑：只在「颜色跳变」附近扩散混合，把量化产生的硬台阶变成有宽度的渐变。
	 *  每轮只把边界向外扩 1 texel，因此不会影响大片同色区域，也不会跨过足够宽的 gutter。 */
	void SmoothColorBoundaries(TArray<FColor>& Pixels, int32 Width, int32 Height, int32 Radius, int32 EdgeDelta)
	{
		if (Radius <= 0 || Width <= 2 || Height <= 2)
		{
			return;
		}

		const int32 Count = Width * Height;
		TArray<uint8> Active;
		Active.Init(0, Count);

		// 种子：8 邻域存在明显色差的位置
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 Index = Y * Width + X;
				if (Pixels[Index].A == 0)
				{
					continue;
				}
				for (int32 OffsetY = -1; OffsetY <= 1 && Active[Index] == 0; ++OffsetY)
				{
					for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
					{
						const int32 NeighborX = X + OffsetX;
						const int32 NeighborY = Y + OffsetY;
						if (NeighborX < 0 || NeighborX >= Width || NeighborY < 0 || NeighborY >= Height)
						{
							continue;
						}
						const FColor& Neighbor = Pixels[NeighborY * Width + NeighborX];
						if (Neighbor.A == 0)
						{
							continue;
						}
						if (MaxChannelDelta(Pixels[Index], Neighbor) > EdgeDelta)
						{
							Active[Index] = 1;
							break;
						}
					}
				}
			}
		}

		for (int32 Pass = 0; Pass < Radius; ++Pass)
		{
			// 边界带逐轮向外扩 1 texel
			TArray<uint8> NextActive = Active;
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					if (Active[Y * Width + X] == 0)
					{
						continue;
					}
					for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
					{
						for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
						{
							const int32 NeighborX = X + OffsetX;
							const int32 NeighborY = Y + OffsetY;
							if (NeighborX < 0 || NeighborX >= Width || NeighborY < 0 || NeighborY >= Height)
							{
								continue;
							}
							if (Pixels[NeighborY * Width + NeighborX].A != 0)
							{
								NextActive[NeighborY * Width + NeighborX] = 1;
							}
						}
					}
				}
			}

			TArray<FColor> Next = Pixels;
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					const int32 Index = Y * Width + X;
					if (NextActive[Index] == 0 || Pixels[Index].A == 0)
					{
						continue;
					}

					FLinearColor Sum(0.f, 0.f, 0.f, 0.f);
					float WeightSum = 0.f;
					for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
					{
						for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
						{
							const int32 NeighborX = X + OffsetX;
							const int32 NeighborY = Y + OffsetY;
							if (NeighborX < 0 || NeighborX >= Width || NeighborY < 0 || NeighborY >= Height)
							{
								continue;
							}
							const FColor& Neighbor = Pixels[NeighborY * Width + NeighborX];
							if (Neighbor.A == 0)
							{
								continue;
							}
							// 十字方向权重略高，斜向略低，过渡更均匀
							const float Weight = (OffsetX == 0 || OffsetY == 0) ? 1.f : 0.5f;
							Sum += FLinearColor(Neighbor) * Weight;
							WeightSum += Weight;
						}
					}

					if (WeightSum > 0.f)
					{
						Sum /= WeightSum;
						FColor Blended = Sum.ToFColor(true);
						Blended.A = 255;
						Next[Index] = Blended;
					}
				}
			}

			Pixels = MoveTemp(Next);
			Active = MoveTemp(NextActive);
		}
	}

	void BakeToPixels(
		const FCornerData& Data,
		const FPaletteSampler& Sampler,
		int32 Width,
		int32 Height,
		int32 Padding,
		const FNibsT08BakeOptions& Options,
		TArray<FColor>& OutPixels,
		int32& OutBakedTriangles,
		int32& OutBakedTexels,
		int32& OutMatchedTriangles,
		int32& OutTestedTriangles)
	{
		OutPixels.Init(FColor(0, 0, 0, 0), Width * Height);
		TArray<uint8> Filled;
		Filled.Init(0, Width * Height);

		const float TexelScaleX = static_cast<float>(Width);
		const float TexelScaleY = static_cast<float>(Height);
		const bool bSupersample = Options.bSupersampleBake;
		const bool bCoverage = Options.bBakeCoverageSampling;
		const int32 CoverageN = FMath::Clamp(Options.BakeCoverageSubsamples, 2, 8);
		const float FlatAreaThreshold = FMath::Max(Options.FaceFlatAreaThreshold, 0.f);

		// 取调色板的分辨率，用来把「旧 UV 面积」换算成纹素面积
		const float PaletteW = FMath::Max(1.f, static_cast<float>(Sampler.Width));
		const float PaletteH = FMath::Max(1.f, static_cast<float>(Sampler.Height));

		int32 BakedTriangles = 0;
		TArray<FColor> FaceExpectedColors;
		FaceExpectedColors.Init(FColor(0, 0, 0, 255), Data.TriangleCount);

		for (int32 Triangle = 0; Triangle < Data.TriangleCount; ++Triangle)
		{
			const int32 Base = Triangle * 3;
			const FVector2f UV0 = Data.NewUVs[Base + 0];
			const FVector2f UV1 = Data.NewUVs[Base + 1];
			const FVector2f UV2 = Data.NewUVs[Base + 2];
			const FVector2f P0(UV0.X * TexelScaleX, UV0.Y * TexelScaleY);
			const FVector2f P1(UV1.X * TexelScaleX, UV1.Y * TexelScaleY);
			const FVector2f P2(UV2.X * TexelScaleX, UV2.Y * TexelScaleY);

			const FVector2f E1 = P1 - P0;
			const FVector2f E2 = P2 - P0;
			const float Area2 = E1.X * E2.Y - E1.Y * E2.X;
			if (FMath::Abs(Area2) < 1e-6f)
			{
				continue;
			}

			const FVector2f OldUV0 = Data.OldUVs[Base + 0];
			const FVector2f OldUV1 = Data.OldUVs[Base + 1];
			const FVector2f OldUV2 = Data.OldUVs[Base + 2];
			const FVector2f OldCenter = (OldUV0 + OldUV1 + OldUV2) / 3.f;

			// 混合模式：只有「旧 UV 里不到 2 个纹素」的面才按单色平铺，
			// 真正有贴图面积的面继续逐纹素采样，保留原贴图细节，不再按面片切色。
			const float OldArea = OldUVTexelArea(Data, Triangle, PaletteW, PaletteH);
			const bool bFaceFlat = !bCoverage && Options.bFlattenFaces && OldArea <= FlatAreaThreshold;

			const bool bUseVertexColor = Data.bHasVertexColorGradient && Data.VertexColors.IsValidIndex(Base + 2);
			const FLinearColor VC0 = bUseVertexColor ? Data.VertexColors[Base + 0] : FLinearColor::White;
			const FLinearColor VC1 = bUseVertexColor ? Data.VertexColors[Base + 1] : FLinearColor::White;
			const FLinearColor VC2 = bUseVertexColor ? Data.VertexColors[Base + 2] : FLinearColor::White;

			FColor FlatColor(0, 0, 0, 255);
			if (bFaceFlat)
			{
				FlatColor = Sampler.SampleUV(OldCenter);
				FlatColor.A = 255;
				FaceExpectedColors[Triangle] = bUseVertexColor
					? ApplyVertexColor(FlatColor, (VC0 + VC1 + VC2) / 3.f)
					: FlatColor;
			}
			else
			{
				const FColor CenterColor = Sampler.SampleUV(OldCenter);
				FaceExpectedColors[Triangle] = bUseVertexColor
					? ApplyVertexColor(CenterColor, (VC0 + VC1 + VC2) / 3.f)
					: CenterColor;
			}

			// 把屏幕点 P 反解成三角形重心坐标
			const auto BaryAt = [&P0, &P1, &P2, Area2](const FVector2f& P, float& OutW0, float& OutW1, float& OutW2)
			{
				const FVector2f V0 = P1 - P;
				const FVector2f V1 = P2 - P;
				OutW0 = (V0.X * V1.Y - V0.Y * V1.X) / Area2;
				const FVector2f V2 = P2 - P;
				const FVector2f V3 = P0 - P;
				OutW1 = (V2.X * V3.Y - V2.Y * V3.X) / Area2;
				OutW2 = 1.f - OutW0 - OutW1;
			};

			const int32 MinX = FMath::Clamp(FMath::FloorToInt(FMath::Min3(P0.X, P1.X, P2.X)) - 1, 0, Width - 1);
			const int32 MaxX = FMath::Clamp(FMath::CeilToInt(FMath::Max3(P0.X, P1.X, P2.X)) + 1, 0, Width - 1);
			const int32 MinY = FMath::Clamp(FMath::FloorToInt(FMath::Min3(P0.Y, P1.Y, P2.Y)) - 1, 0, Height - 1);
			const int32 MaxY = FMath::Clamp(FMath::CeilToInt(FMath::Max3(P0.Y, P1.Y, P2.Y)) + 1, 0, Height - 1);

			bool bAny = false;
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				for (int32 X = MinX; X <= MaxX; ++X)
				{
					const FVector2f P(X + 0.5f, Y + 0.5f);
					float W0 = 0.f;
					float W1 = 0.f;
					float W2 = 0.f;
					BaryAt(P, W0, W1, W2);
					if (W0 < -1e-4f || W1 < -1e-4f || W2 < -1e-4f)
					{
						continue;
					}

					FColor Result;
					if (bFaceFlat)
					{
						Result = FlatColor;
					}
					else if (bCoverage)
					{
						// 覆盖率加权采样：纹素内 N×N 网格，每个子样本回旧 UV 做双线性取色，
						// 线性空间平均（不取众数），边界过渡由真实面积比例决定
						FLinearColor LinearSum(0.f, 0.f, 0.f, 1.f);
						for (int32 SY = 0; SY < CoverageN; ++SY)
						{
							for (int32 SX = 0; SX < CoverageN; ++SX)
							{
								const FVector2f SubOffset(
									(static_cast<float>(SX) + 0.5f) / static_cast<float>(CoverageN) - 0.5f,
									(static_cast<float>(SY) + 0.5f) / static_cast<float>(CoverageN) - 0.5f);
								float S0 = 0.f;
								float S1 = 0.f;
								float S2 = 0.f;
								BaryAt(P + SubOffset, S0, S1, S2);
								const FVector2f SubOldUV = OldUV0 * S0 + OldUV1 * S1 + OldUV2 * S2;
								LinearSum += Sampler.SampleUVBilinear(SubOldUV);
							}
						}
						LinearSum /= static_cast<float>(CoverageN * CoverageN);
						Result = LinearSum.ToFColor(true);
						Result.A = 255;
					}
					else if (bSupersample)
					{
						FColor Subsamples[4];
						const FVector2f Offsets[4] = {
							FVector2f(-0.25f, -0.25f), FVector2f(0.25f, -0.25f),
							FVector2f(-0.25f, 0.25f), FVector2f(0.25f, 0.25f) };
						for (int32 Sub = 0; Sub < 4; ++Sub)
						{
							float S0 = 0.f;
							float S1 = 0.f;
							float S2 = 0.f;
							BaryAt(P + Offsets[Sub], S0, S1, S2);
							const FVector2f SubOldUV = OldUV0 * S0 + OldUV1 * S1 + OldUV2 * S2;
							Subsamples[Sub] = Sampler.SampleUV(SubOldUV);
						}
						Result = CombineSubsamples(Subsamples[0], Subsamples[1], Subsamples[2], Subsamples[3]);
					}
					else
					{
						const FVector2f OldUV = OldUV0 * W0 + OldUV1 * W1 + OldUV2 * W2;
						Result = Sampler.SampleUV(OldUV);
					}

					if (bUseVertexColor)
					{
						const FLinearColor VC = VC0 * W0 + VC1 * W1 + VC2 * W2;
						Result = ApplyVertexColor(Result, VC);
					}
					const int32 Index = Y * Width + X;
					OutPixels[Index] = Result;
					Filled[Index] = 1;
					bAny = true;
				}
			}
			if (bAny)
			{
				++BakedTriangles;
			}
		}

		int32 Texels = 0;
		for (const uint8 Value : Filled)
		{
			Texels += Value ? 1 : 0;
		}

		// 自检：新 UV 质心处烘焙到的像素，应与旧 UV 质心采到的颜色一致
		// （能抓到角点错位、UV 岛互相覆盖、行序翻转等问题）
		int32 MatchedTriangles = 0;
		int32 TestedTriangles = 0;
		for (int32 Triangle = 0; Triangle < Data.TriangleCount; ++Triangle)
		{
			const int32 Base = Triangle * 3;
			const FVector2f NewCenter = (Data.NewUVs[Base + 0] + Data.NewUVs[Base + 1] + Data.NewUVs[Base + 2]) / 3.f;
			const FVector2f OldCenter = (Data.OldUVs[Base + 0] + Data.OldUVs[Base + 1] + Data.OldUVs[Base + 2]) / 3.f;
			const int32 X = FMath::Clamp(FMath::FloorToInt(NewCenter.X * Width), 0, Width - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt(NewCenter.Y * Height), 0, Height - 1);
			const int32 Index = Y * Width + X;
			if (!Filled[Index])
			{
				continue;
			}
			++TestedTriangles;
			const FColor Expected = FaceExpectedColors.IsValidIndex(Triangle)
				? FaceExpectedColors[Triangle]
				: Sampler.SampleUV(OldCenter);
			if (MaxChannelDelta(OutPixels[Index], Expected) <= 24)
			{
				++MatchedTriangles;
			}
		}
		OutMatchedTriangles = MatchedTriangles;
		OutTestedTriangles = TestedTriangles;

		// padding：把已填 texel 向外扩，避免双线性采样串到相邻 UV 岛。
		// 这里「取邻域中出现次数最多的颜色」而不是求平均：
		// 平均会把相邻两个 UV 岛的颜色混成一条过渡带，放大后就是可见的缝；
		// 直接复制最近岛的颜色，gutter 只保留单一岛的颜色，边缘更干净。
		const auto ColorKey = [](const FColor& Color)
		{
			return (static_cast<uint32>(Color.R) << 16) | (static_cast<uint32>(Color.G) << 8) | static_cast<uint32>(Color.B);
		};
		for (int32 Round = 0; Round < FMath::Max(Padding, 0); ++Round)
		{
			TArray<FColor> Next = OutPixels;
			TArray<uint8> NextFilled = Filled;
			bool bChanged = false;
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					const int32 Index = Y * Width + X;
					if (Filled[Index])
					{
						continue;
					}
					TArray<uint32, TInlineAllocator<8>> Keys;
					for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
					{
						const int32 NeighborY = Y + OffsetY;
						if (NeighborY < 0 || NeighborY >= Height)
						{
							continue;
						}
						for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
						{
							const int32 NeighborX = X + OffsetX;
							if (NeighborX < 0 || NeighborX >= Width)
							{
								continue;
							}
							const int32 NeighborIndex = NeighborY * Width + NeighborX;
							if (!Filled[NeighborIndex])
							{
								continue;
							}
							Keys.Add(ColorKey(OutPixels[NeighborIndex]));
						}
					}
					if (Keys.Num() == 0)
					{
						continue;
					}

					uint32 BestKey = Keys[0];
					int32 BestCount = 0;
					for (const uint32 Candidate : Keys)
					{
						int32 Count = 0;
						for (const uint32 Other : Keys)
						{
							Count += (Other == Candidate) ? 1 : 0;
						}
						if (Count > BestCount)
						{
							BestCount = Count;
							BestKey = Candidate;
						}
					}

					Next[Index] = FColor(
						static_cast<uint8>((BestKey >> 16) & 0xFF),
						static_cast<uint8>((BestKey >> 8) & 0xFF),
						static_cast<uint8>(BestKey & 0xFF),
						255);
					NextFilled[Index] = 1;
					bChanged = true;
				}
			}
			OutPixels = MoveTemp(Next);
			Filled = MoveTemp(NextFilled);
			if (!bChanged)
			{
				break;
			}
		}

		OutBakedTriangles = BakedTriangles;
		OutBakedTexels = Texels;
	}

	// ------------------------------------------------------------------
	// 效果区 / 非效果区
	// ------------------------------------------------------------------

	struct FEffectZoneResult
	{
		TArray<uint8> PolygonIsEffect;
		int32 EffectFaces = 0;
		int32 BaseFaces = 0;
		TArray<FString> MatchedHexes;
		TArray<FString> RequestedHexes;
		TArray<int32> RequestedFaceCounts;
	};

	void ClassifyEffectZone(
		const FMeshDescription& Mesh,
		const FCornerData& Data,
		const FPaletteSampler& Sampler,
		const FNibsT08BakeOptions& Options,
		FEffectZoneResult& OutResult)
	{
		OutResult = FEffectZoneResult();
		const int32 PolygonCount = Mesh.Polygons().GetArraySize();
		OutResult.PolygonIsEffect.Init(0, PolygonCount);

		TArray<FColor> FaceColors;
		TArray<bool> bHasColor;
		FaceColors.Init(FColor(0, 0, 0, 255), PolygonCount);
		bHasColor.Init(false, PolygonCount);

		for (const FPolygonID PolygonID : Mesh.Polygons().GetElementIDs())
		{
			const TArrayView<const FTriangleID> PolygonTriangles = Mesh.GetPolygonTriangles(PolygonID);
			if (PolygonTriangles.Num() == 0)
			{
				continue;
			}
			const int32 TriangleValue = PolygonTriangles[0].GetValue();
			const int32 Base = TriangleValue * 3;
			if (!Data.OldUVs.IsValidIndex(Base + 2))
			{
				continue;
			}
			const FVector2f Center = (Data.OldUVs[Base + 0] + Data.OldUVs[Base + 1] + Data.OldUVs[Base + 2]) / 3.f;
			FaceColors[PolygonID.GetValue()] = Sampler.SampleUV(Center);
			bHasColor[PolygonID.GetValue()] = true;
		}

		TArray<FColor> RequestedColors;
		TArray<FString> RequestedHexes;
		for (const FString& Hex : Options.EffectZoneColors)
		{
			const FString Normalized = NormalizeHex(Hex);
			if (!Normalized.IsEmpty())
			{
				RequestedColors.Add(HexToColor(Normalized));
				RequestedHexes.Add(Normalized);
			}
		}

		// 没指定就用「最大色块」
		if (RequestedColors.Num() == 0)
		{
			TArray<FColor> Distinct;
			TArray<int32> Counts;
			for (const FPolygonID PolygonID : Mesh.Polygons().GetElementIDs())
			{
				if (!bHasColor[PolygonID.GetValue()])
				{
					continue;
				}
				const FColor& Sample = FaceColors[PolygonID.GetValue()];
				int32 Found = INDEX_NONE;
				for (int32 Index = 0; Index < Distinct.Num(); ++Index)
				{
					if (MaxChannelDelta(Distinct[Index], Sample) <= 4)
					{
						Found = Index;
						break;
					}
				}
				if (Found == INDEX_NONE)
				{
					Distinct.Add(Sample);
					Counts.Add(1);
				}
				else
				{
					++Counts[Found];
				}
			}

			int32 Best = INDEX_NONE;
			int32 BestCount = 0;
			for (int32 Index = 0; Index < Counts.Num(); ++Index)
			{
				if (Counts[Index] > BestCount)
				{
					BestCount = Counts[Index];
					Best = Index;
				}
			}
			if (Best != INDEX_NONE)
			{
				RequestedColors.Add(Distinct[Best]);
				RequestedHexes.Add(ColorToHex(Distinct[Best]));
			}
		}

		TArray<bool> Matched;
		Matched.Init(false, RequestedColors.Num());
		OutResult.RequestedHexes = RequestedHexes;
		OutResult.RequestedFaceCounts.Init(0, RequestedColors.Num());
		const int32 Tolerance = FMath::Clamp(Options.ColorTolerance, 0, 255);

		for (const FPolygonID PolygonID : Mesh.Polygons().GetElementIDs())
		{
			const int32 Value = PolygonID.GetValue();
			if (!bHasColor[Value] || RequestedColors.Num() == 0)
			{
				++OutResult.BaseFaces;
				continue;
			}

			const FColor& Sample = FaceColors[Value];
			int32 BestIndex = INDEX_NONE;
			int32 BestDelta = MAX_int32;
			for (int32 Index = 0; Index < RequestedColors.Num(); ++Index)
			{
				const int32 Delta = MaxChannelDelta(RequestedColors[Index], Sample);
				if (Delta < BestDelta)
				{
					BestDelta = Delta;
					BestIndex = Index;
				}
			}

			if (BestIndex != INDEX_NONE && BestDelta <= Tolerance)
			{
				OutResult.PolygonIsEffect[Value] = 1;
				Matched[BestIndex] = true;
				if (OutResult.RequestedFaceCounts.IsValidIndex(BestIndex))
				{
					++OutResult.RequestedFaceCounts[BestIndex];
				}
				++OutResult.EffectFaces;
			}
			else
			{
				++OutResult.BaseFaces;
			}
		}

		for (int32 Index = 0; Index < Matched.Num(); ++Index)
		{
			if (Matched[Index])
			{
				OutResult.MatchedHexes.Add(RequestedHexes[Index]);
			}
		}
	}

	// ------------------------------------------------------------------
	// 贴图 / 材质资产
	// ------------------------------------------------------------------

	void WriteTextureSource(UTexture2D* Texture, int32 Width, int32 Height, const TArray<FColor>& Pixels, bool bGenerateMips)
	{
		Texture->Source.Init(Width, Height, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->SRGB = true;
		Texture->CompressionSettings = TC_Default;
		// 原贴图的柔和感一部分来自运行时的 BC 压缩与 mip 平均；
		// 这里保留 mip 生成并允许流送，让缩小观看时的像素感继续被抹平。
		Texture->MipGenSettings = bGenerateMips ? TMGS_FromTextureGroup : TMGS_NoMipmaps;
		Texture->NeverStream = !bGenerateMips;
		Texture->Filter = TF_Bilinear;
		Texture->UpdateResource();

		// NullRHI / 无头模式下 UpdateResource 可能不生成平台数据，这里兜底直接塞 BGRA8
		if (!Texture->GetPlatformData() || Texture->GetPlatformData()->Mips.Num() == 0)
		{
			FTexturePlatformData* PlatformData = new FTexturePlatformData();
			PlatformData->SizeX = Width;
			PlatformData->SizeY = Height;
			PlatformData->PackedData = 1;
			PlatformData->PixelFormat = PF_B8G8R8A8;

			FTexture2DMipMap* Mip = new FTexture2DMipMap(Width, Height, 1);
			Mip->BulkData.Lock(LOCK_READ_WRITE);
			void* Dest = Mip->BulkData.Realloc(static_cast<int64>(Width) * Height * 4);
			FMemory::Memcpy(Dest, Pixels.GetData(), static_cast<SIZE_T>(Width) * Height * 4);
			Mip->BulkData.Unlock();
			PlatformData->Mips.Add(Mip);
			Texture->SetPlatformData(PlatformData);
		}

		Texture->PostEditChange();
		Texture->MarkPackageDirty();
	}

	UTexture2D* CreateBakedTexture(
		const FString& Folder,
		const FString& AssetName,
		int32 Width,
		int32 Height,
		const TArray<FColor>& Pixels,
		bool bGenerateMips,
		bool& bOutCreated)
	{
		bOutCreated = false;
		const FString ObjectPath = ObjectPathOf(Folder, AssetName);

		if (UTexture2D* Existing = LoadObject<UTexture2D>(nullptr, *ObjectPath))
		{
			WriteTextureSource(Existing, Width, Height, Pixels, bGenerateMips);
			return Existing;
		}

		UPackage* Package = CreatePackage(*FString::Printf(TEXT("%s/%s"), *Folder, *AssetName));
		UTexture2D* Texture = NewObject<UTexture2D>(Package, *AssetName, RF_Public | RF_Standalone);
		if (!Texture)
		{
			return nullptr;
		}
		WriteTextureSource(Texture, Width, Height, Pixels, bGenerateMips);
		FAssetRegistryModule::AssetCreated(Texture);
		Package->MarkPackageDirty();
		bOutCreated = true;
		return Texture;
	}

	UMaterial* CreateBakedMaterial(
		const FString& Folder,
		const FString& AssetName,
		UTexture2D* Texture,
		EBlendMode BlendMode,
		bool bTwoSidedAsSource,
		bool& bOutCreated)
	{
		bOutCreated = false;
		const FString ObjectPath = ObjectPathOf(Folder, AssetName);

		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		if (!Material)
		{
			UMaterialFactoryNew* Factory = NewObject<UMaterialFactoryNew>();
			Material = Cast<UMaterial>(AssetTools.CreateAsset(AssetName, Folder, UMaterial::StaticClass(), Factory));
			if (!Material)
			{
				return nullptr;
			}
			bOutCreated = true;
		}

		Material->Modify();
		Material->BlendMode = BlendMode;
		Material->TwoSided = bTwoSidedAsSource;
		if (BlendMode == BLEND_Masked)
		{
			Material->OpacityMaskClipValue = 0.333f;
		}

		UMaterialEditingLibrary::DeleteAllMaterialExpressions(Material);

		UMaterialExpressionTextureSampleParameter2D* TextureSample = Cast<UMaterialExpressionTextureSampleParameter2D>(
			UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureSampleParameter2D::StaticClass(), -450, 0));
		if (!TextureSample)
		{
			return nullptr;
		}
		TextureSample->ParameterName = FName(BakedTextureParamName);
		TextureSample->SamplerType = SAMPLERTYPE_Color;
		TextureSample->Texture = Texture;
		UMaterialEditingLibrary::ConnectMaterialProperty(TextureSample, TEXT("RGB"), MP_BaseColor);
		if (BlendMode == BLEND_Masked)
		{
			UMaterialEditingLibrary::ConnectMaterialProperty(TextureSample, TEXT("A"), MP_OpacityMask);
		}

		UMaterialEditingLibrary::RecompileMaterial(Material);
		Material->PostEditChange();
		Material->GetOutermost()->MarkPackageDirty();
		return Material;
	}

	// ------------------------------------------------------------------
	// 单个网格
	// ------------------------------------------------------------------

	bool ProcessMesh(const FString& AssetPath, const FNibsT08BakeOptions& Options, FNibsT08BakeMeshResult& OutResult, FString& OutFail)
	{
		OutResult = FNibsT08BakeMeshResult();
		OutResult.AssetPath = AssetPath;
		OutResult.AssetName = FPaths::GetBaseFilename(AssetPath);
		OutResult.TextureSize = Options.TextureSize;

		const FString WriteRoot = NormalizeRoot(Options.AllowedWriteRoot);
		if (!IsUnderRoot(AssetPath, WriteRoot))
		{
			OutFail = FString::Printf(TEXT("不在允许改写的根 %s 内（只允许改副本）"), *WriteRoot);
			return false;
		}

		USkeletalMesh* Mesh = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPath));
		if (!Mesh)
		{
			OutFail = TEXT("只支持 SkeletalMesh");
			return false;
		}

		const int32 LODCount = Mesh->GetLODNum();
		TArray<int32> ExtraMeshDescriptionLODs;
		int32 WorkLOD = INDEX_NONE;
		for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		{
			if (!Mesh->GetMeshDescription(LODIndex))
			{
				continue;
			}
			if (WorkLOD == INDEX_NONE)
			{
				WorkLOD = LODIndex;
			}
			else
			{
				ExtraMeshDescriptionLODs.Add(LODIndex);
			}
		}
		if (WorkLOD == INDEX_NONE)
		{
			OutFail = TEXT("没有可编辑的网格描述（无法展开 UV）");
			return false;
		}

		// 源材质与取色贴图（必须在换材质之前取）
		TArray<UMaterialInterface*> SlotMaterials;
		TArray<FName> SlotNameList;
		for (const FSkeletalMaterial& Material : Mesh->GetMaterials())
		{
			SlotMaterials.Add(Material.MaterialInterface.Get());
			SlotNameList.Add(Material.MaterialSlotName);
		}

		EBlendMode SourceBlendMode = BLEND_Opaque;
		bool bSourceTwoSided = false;
		if (SlotMaterials.Num() > 0 && SlotMaterials[0])
		{
			SourceBlendMode = SlotMaterials[0]->GetBlendMode();
			bSourceTwoSided = SlotMaterials[0]->IsTwoSided();
		}

		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNameList, SlotInfo);
		FPaletteSampler Sampler;
		FString PaletteName;
		if (!PickPalette(FNibsT08AuditOptions(), SlotInfo.Textures, Sampler, PaletteName))
		{
			OutFail = TEXT("材质里没有可读的底色贴图，取不到外观");
			return false;
		}
		OutResult.PaletteTexture = PaletteName;

		Mesh->ModifyMeshDescription(WorkLOD, /*bInAlwaysMarkPackageDirty*/ true);
		FMeshDescription* MeshDescription = Mesh->GetMeshDescription(WorkLOD);
		if (!MeshDescription)
		{
			Sampler.Shutdown();
			OutFail = TEXT("取不到网格描述");
			return false;
		}

		// 1) 先把原始切线回填（此时旧 UV0 还在，按位置 + UV 才能对上）
		const float TangentMatchRatio = RestoreImportedTangents(Mesh, WorkLOD, *MeshDescription);

		// 2) 取角点数据并全量重展开
		FCornerData Corners;
		FString GatherFail;
		if (!GatherCorners(*MeshDescription, Corners, GatherFail))
		{
			Sampler.Shutdown();
			OutFail = GatherFail;
			return false;
		}

		FNibsT08BakeLODResult LODResult;
		LODResult.LodIndex = WorkLOD;
		LODResult.TriangleCount = Corners.TriangleCount;
		LODResult.SoupVertexCount = Corners.WeldedPositions.Num();

		int32 Islands = 0;
		float Coverage = 0.f;
		FString UnwrapFail;
		if (!ComputeAtlas(Corners, Options, Islands, Coverage, UnwrapFail))
		{
			Sampler.Shutdown();
			OutFail = UnwrapFail;
			return false;
		}
		LODResult.ChartCount = Islands;
		LODResult.UVAreaCoverage = Coverage;

		// 3) 效果区判定（用旧 UV 采色）
		FEffectZoneResult EffectZone;
		ClassifyEffectZone(*MeshDescription, Corners, Sampler, Options, EffectZone);
		OutResult.EffectFaces = EffectZone.EffectFaces;
		OutResult.BaseFaces = EffectZone.BaseFaces;
		OutResult.MatchedEffectColors = EffectZone.MatchedHexes;

		// 4) 烘焙到贴图
		TArray<FColor> Pixels;
		int32 BakedTriangles = 0;
		int32 BakedTexels = 0;
		int32 MatchedTriangles = 0;
		int32 TestedTriangles = 0;
		const int32 TextureSize = FMath::Max(Options.TextureSize, 64);
		const bool bCoverageMode = Options.bBakeCoverageSampling;
		const int32 BakeScale = bCoverageMode ? 1 : FMath::Clamp(Options.BakeSupersampleScale, 1, 4);
		const int32 BakeSize = TextureSize * BakeScale;
		const int32 BakePadding = FMath::Max(Options.Padding * BakeScale, BakeScale);

		TArray<FColor> HighPixels;
		BakeToPixels(Corners, Sampler, BakeSize, BakeSize, BakePadding, Options, HighPixels,
			BakedTriangles, BakedTexels, MatchedTriangles, TestedTriangles);
		if (BakeScale > 1)
		{
			// 模拟原贴图 BC 压缩的块内混色：高密度采样后盒式降采样，色块边界产生真实的中间色
			BoxDownsample(HighPixels, BakeSize, BakeSize, BakeScale, Pixels);
			BakedTexels /= (BakeScale * BakeScale);
		}
		else
		{
			Pixels = MoveTemp(HighPixels);
		}

		// 色块边界定向平滑：把量化产生的硬台阶过渡成有宽度的渐变
		SmoothColorBoundaries(Pixels, TextureSize, TextureSize, Options.BakeSmoothRadius, Options.BakeSmoothEdgeDelta);
		Sampler.Shutdown();

		LODResult.BakedTriangles = BakedTriangles;
		LODResult.BakedTexels = BakedTexels;
		LODResult.ColorMatchTriangles = MatchedTriangles;
		LODResult.ColorMatchTested = TestedTriangles;

		TArray<FString> Warnings;
		if (ExtraMeshDescriptionLODs.Num() > 0)
		{
			Warnings.Add(FString::Printf(TEXT("LOD%d 也有网格描述，本次只展开 LOD%d"), ExtraMeshDescriptionLODs[0], WorkLOD));
		}
		if (BakedTriangles < Corners.TriangleCount)
		{
			Warnings.Add(FString::Printf(TEXT("%d 个三角形在新 UV 空间退化，未烘进贴图"), Corners.TriangleCount - BakedTriangles));
		}
		if (EffectZone.EffectFaces == 0 && Options.bDualZone)
		{
			Warnings.Add(TEXT("效果区没有命中任何面（检查 EffectZoneColors / 容差）"));
		}
		if (TangentMatchRatio < 0.999f)
		{
			Warnings.Add(FString::Printf(TEXT("法线不完整：仅 %.1f%% 角点有效，空缺已就近回填"), TangentMatchRatio * 100.f));
		}
		LODResult.VertexColorNote = Corners.bHasVertexColorGradient
			? FString::Printf(TEXT("顶点色渐变已烘入贴图（非白角点 %d/%d）"), Corners.NonWhiteColorCorners, Corners.Num())
			: FString(TEXT("源顶点色全白，无顶点色渐变可烘"));
		LODResult.Warnings = FString::Join(Warnings, TEXT("; "));
		OutResult.Lods.Add(LODResult);

		if (!Options.bApply)
		{
			OutResult.Message = FString::Printf(
				TEXT("%s：%d 三角形 -> %d 个 UV 岛，覆盖率 %.1f%%，自检 %d/%d 三角形颜色一致，效果区 %d 面 / 其余 %d 面（探测，未改动资产）"),
				*OutResult.AssetName,
				Corners.TriangleCount,
				Islands,
				Coverage * 100.f,
				MatchedTriangles,
				TestedTriangles,
				EffectZone.EffectFaces,
				EffectZone.BaseFaces);
			return true;
		}

		// 5) 生成贴图与材质
		const FString AssetFolder = FPackageName::GetLongPackagePath(AssetPath);
		const FString TextureFolder = AssetFolder + TEXT("/Textures");
		const FString MaterialFolder = AssetFolder + TEXT("/Materials");
		const FString TextureAssetName = FString(BakedTexturePrefix) + OutResult.AssetName;
		const FString MaterialAssetName = FString(BakedMaterialPrefix) + SanitizeName(OutResult.AssetName);

		bool bTextureCreated = false;
		UTexture2D* BakedTexture = CreateBakedTexture(TextureFolder, TextureAssetName, TextureSize, TextureSize, Pixels, Options.bGenerateMips, bTextureCreated);		if (!BakedTexture)
		{
			OutFail = TEXT("创建烘焙贴图失败");
			return false;
		}
		OutResult.TexturePath = BakedTexture->GetPathName();

		bool bMaterialCreated = false;
		UMaterial* BakedMaterial = CreateBakedMaterial(
			MaterialFolder, MaterialAssetName, BakedTexture, SourceBlendMode, bSourceTwoSided, bMaterialCreated);
		if (!BakedMaterial)
		{
			OutFail = TEXT("创建烘焙材质失败");
			return false;
		}
		OutResult.MaterialPath = BakedMaterial->GetPathName();

		// 6) 写新 UV0
		FStaticMeshAttributes Attributes(*MeshDescription);
		TVertexInstanceAttributesRef<FVector2f> VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
		if (!VertexInstanceUVs.IsValid() || VertexInstanceUVs.GetNumChannels() < 1)
		{
			OutFail = TEXT("网格描述不能写 UV0");
			return false;
		}
		for (int32 Corner = 0; Corner < Corners.Num(); ++Corner)
		{
			VertexInstanceUVs.Set(FVertexInstanceID(Corners.InstanceValues[Corner]), 0, Corners.NewUVs[Corner]);
		}

		// 7) 槽位：本体槽 + 换皮槽（换皮槽位置由 SpecialSlotIndex 指定，默认第二个槽位）
		const bool bDualZone = Options.bDualZone;
		const int32 DesiredGroups = bDualZone ? 2 : 1;
		const FString SpecialSlotName = Options.EffectSlotName.IsEmpty() ? FString(TEXT("T08_Skin")) : Options.EffectSlotName;
		const FString BodySlotName = Options.BaseSlotName.IsEmpty() ? FString(TEXT("T08_Body")) : Options.BaseSlotName;

		// Groups[0] = 换皮面组（被选颜色的面），Groups[1] = 本体面组
		TArray<FPolygonGroupID> Groups;
		for (const FPolygonGroupID GroupID : MeshDescription->PolygonGroups().GetElementIDs())
		{
			Groups.Add(GroupID);
		}
		for (int32 Index = Groups.Num(); Index < DesiredGroups; ++Index)
		{
			Groups.Add(MeshDescription->CreatePolygonGroup());
		}

		TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		if (SlotNames.IsValid())
		{
			SlotNames.Set(Groups[0], FName(bDualZone ? *SpecialSlotName : TEXT("T08_Baked")));
			if (bDualZone && Groups.Num() > 1)
			{
				SlotNames.Set(Groups[1], FName(*BodySlotName));
			}
		}

		for (const FPolygonID PolygonID : MeshDescription->Polygons().GetElementIDs())
		{
			const int32 Value = PolygonID.GetValue();
			const bool bEffect = EffectZone.PolygonIsEffect.IsValidIndex(Value) && EffectZone.PolygonIsEffect[Value] != 0;
			const int32 GroupIndex = (bDualZone && !bEffect) ? 1 : 0;
			MeshDescription->SetPolygonPolygonGroup(PolygonID, Groups[FMath::Min(GroupIndex, Groups.Num() - 1)]);
		}

		for (int32 Index = Groups.Num() - 1; Index >= DesiredGroups; --Index)
		{
			MeshDescription->DeletePolygonGroup(Groups[Index]);
		}

		// 8) 材质槽：默认槽 0 = 本体，槽 1 = 换皮；SpecialSlotIndex=0 时对调
		TArray<FSkeletalMaterial> NewMaterials;
		if (!bDualZone)
		{
			NewMaterials.Emplace(BakedMaterial, FName(TEXT("T08_Baked")), FName(TEXT("T08_Baked")));
			OutResult.SlotNames.Add(TEXT("T08_Baked"));
		}
		else if (Options.SpecialSlotIndex == 0)
		{
			NewMaterials.Emplace(BakedMaterial, FName(*SpecialSlotName), FName(*SpecialSlotName));
			OutResult.SlotNames.Add(SpecialSlotName);
			NewMaterials.Emplace(BakedMaterial, FName(*BodySlotName), FName(*BodySlotName));
			OutResult.SlotNames.Add(BodySlotName);
		}
		else
		{
			NewMaterials.Emplace(BakedMaterial, FName(*BodySlotName), FName(*BodySlotName));
			OutResult.SlotNames.Add(BodySlotName);
			NewMaterials.Emplace(BakedMaterial, FName(*SpecialSlotName), FName(*SpecialSlotName));
			OutResult.SlotNames.Add(SpecialSlotName);
		}
		for (const FSkeletalMaterial& Material : NewMaterials)
		{
			OutResult.SlotMaterials.Add(BakedMaterial->GetPathName());
		}

		Mesh->Modify();
		Mesh->GetMaterials() = NewMaterials;

		// 9) 提交 + 重建
		ITargetPlatformManagerModule& PlatformManager =
			FModuleManager::LoadModuleChecked<ITargetPlatformManagerModule>(TEXT("TargetPlatform"));
		const ITargetPlatform* RunningPlatform = PlatformManager.GetRunningTargetPlatform();

		// 法线保真：重建时关掉法线/切线重算，保留步骤 1 回填的原始平滑法线
		// （重算会按 60° 折角重新切硬边，低模怪会出现面片感，法线渐变丢失）
		if (FSkeletalMeshLODInfo* LODInfoPtr = Mesh->GetLODInfo(WorkLOD))
		{
			LODInfoPtr->BuildSettings.bRecomputeNormals = false;
			LODInfoPtr->BuildSettings.bRecomputeTangents = false;
		}

		Mesh->CommitMeshDescription(WorkLOD);
		Mesh->BuildLODModel(RunningPlatform, WorkLOD);
		Mesh->Build();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });

		const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
		if (!RenderData || !RenderData->LODRenderData.IsValidIndex(WorkLOD))
		{
			OutFail = TEXT("重建后没有渲染数据");
			return false;
		}
		const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[WorkLOD];
		OutResult.Lods[0].SectionCountAfter = LODData.RenderSections.Num();
		OutResult.Lods[0].bCommitted = true;
		OutResult.bModified = true;

		TArray<FString> FatalWarnings;
		if (LODData.RenderSections.Num() <= 0)
		{
			FatalWarnings.Add(TEXT("重建后没有 Section"));
		}
		for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
		{
			if (Section.MaterialIndex >= static_cast<uint16>(NewMaterials.Num()))
			{
				FatalWarnings.Add(TEXT("Section 材质下标越界"));
				break;
			}
		}
		if (FatalWarnings.Num() > 0)
		{
			OutFail = FString::Join(FatalWarnings, TEXT("; "));
			return false;
		}

		// 9.1) 槽位自检：重建后的渲染 Section 三角数按材质槽汇总，必须与划槽结果一致
		// （网格描述直接编辑后，Section 的材质下标由 ImportedMaterialSlotName 重新匹配；
		//   若槽名/顺序错位，Section 会挂到相反的材质槽，这里兜底报出来）
		if (bDualZone && NewMaterials.Num() == 2 && OutResult.SlotNames.Num() == 2)
		{
			int32 TriBySlot[2] = { 0, 0 };
			for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
			{
				TriBySlot[FMath::Clamp<int32>(Section.MaterialIndex, 0, 1)] += static_cast<int32>(Section.NumTriangles);
			}
			int32 ExpectedEffectTris = 0;
			int32 ExpectedBaseTris = 0;
			for (const FPolygonID PolygonID : MeshDescription->Polygons().GetElementIDs())
			{
				const int32 TriCount = MeshDescription->GetPolygonTriangles(PolygonID).Num();
				const int32 Value = PolygonID.GetValue();
				const bool bEffect = EffectZone.PolygonIsEffect.IsValidIndex(Value) && EffectZone.PolygonIsEffect[Value] != 0;
				if (bEffect)
				{
					ExpectedEffectTris += TriCount;
				}
				else
				{
					ExpectedBaseTris += TriCount;
				}
			}
			const int32 SpecialSlot = FMath::Clamp(Options.SpecialSlotIndex, 0, 1);
			const int32 BodySlot = 1 - SpecialSlot;
			if (TriBySlot[SpecialSlot] != ExpectedEffectTris || TriBySlot[BodySlot] != ExpectedBaseTris)
			{
				Warnings.Add(FString::Printf(
					TEXT("槽位自检不符：%s(槽%d) %d 三角形 / 期望 %d，%s(槽%d) %d 三角形 / 期望 %d"),
					*OutResult.SlotNames[SpecialSlot], SpecialSlot, TriBySlot[SpecialSlot], ExpectedEffectTris,
					*OutResult.SlotNames[BodySlot], BodySlot, TriBySlot[BodySlot], ExpectedBaseTris));
			}
		}

		// 10) 保存
		if (Options.bSaveAssets)
		{
			TArray<UPackage*> Packages;
			Packages.Add(Mesh->GetOutermost());
			Packages.Add(BakedTexture->GetOutermost());
			Packages.Add(BakedMaterial->GetOutermost());
			for (UPackage* Package : Packages)
			{
				Package->MarkPackageDirty();
			}
			OutResult.bSaved = FEditorFileUtils::PromptForCheckoutAndSave(Packages, /*bCheckDirty*/ false, /*bPromptToSave*/ false)
				== FEditorFileUtils::EPromptReturnCode::PR_Success;
		}

		OutResult.Message = FString::Printf(
			TEXT("%s：%d 三角形 -> %d 个 UV 岛（覆盖率 %.1f%%），自检 %d/%d 三角形颜色一致，%d 面效果区 / %d 面其余，%d 个 Section%s%s"),
			*OutResult.AssetName,
			Corners.TriangleCount,
			Islands,
			Coverage * 100.f,
			MatchedTriangles,
			TestedTriangles,
			EffectZone.EffectFaces,
			EffectZone.BaseFaces,
			OutResult.Lods[0].SectionCountAfter,
			OutResult.bSaved ? TEXT("，已保存") : TEXT("，已重建（未保存）"),
			Warnings.Num() > 0 ? *FString::Printf(TEXT("；%s"), *FString::Join(Warnings, TEXT("; "))) : TEXT(""));
		return true;
	}

	// ------------------------------------------------------------------
	// 批量与报告
	// ------------------------------------------------------------------

	TArray<FString> CollectMeshPaths(const FString& RootPath)
	{
		TArray<FString> AssetPaths;
		if (RootPath.IsEmpty())
		{
			return AssetPaths;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.PackagePaths.Add(FName(*RootPath));
		Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());

		TArray<FAssetData> AssetDataList;
		AssetRegistry.GetAssets(Filter, AssetDataList);
		for (const FAssetData& AssetData : AssetDataList)
		{
			AssetPaths.Add(AssetData.GetObjectPathString());
		}
		return AssetPaths;
	}

	FString ResolveOutputDir(const FNibsT08BakeOptions& Options)
	{
		return Options.OutputDirOverride.IsEmpty() ? GetBakeReportDirInternal() : Options.OutputDirOverride;
	}

	void SaveReportJson(const FNibsT08BakeResult& Result, const FString& JsonPath)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(JsonPath), true);

		TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(FNibsT08BakeResult::StaticStruct(), &Result, JsonObject))
		{
			return;
		}
		JsonObject->RemoveField(TEXT("jsonPath"));

		FString JsonText;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonText);
		if (FJsonSerializer::Serialize(JsonObject, Writer))
		{
			FFileHelper::SaveStringToFile(JsonText, *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}
	}

	void RunBatch(const TArray<FString>& AssetPaths, const FString& ScopeName, const FNibsT08BakeOptions& Options, FNibsT08BakeResult& OutResult)
	{
		OutResult = FNibsT08BakeResult();
		OutResult.OutputDir = ResolveOutputDir(Options);

		TArray<FString> SkippedReasons;
		for (const FString& AssetPath : AssetPaths)
		{
			if (AssetPath.IsEmpty())
			{
				continue;
			}

			FNibsT08BakeMeshResult MeshResult;
			FString FailReason;
			if (ProcessMesh(AssetPath, Options, MeshResult, FailReason))
			{
				if (MeshResult.bModified)
				{
					++OutResult.AppliedCount;
				}
				OutResult.Meshes.Add(MeshResult);
			}
			else
			{
				++OutResult.SkippedCount;
				SkippedReasons.Add(FString::Printf(TEXT("%s：%s"), *FPaths::GetBaseFilename(AssetPath), *FailReason));
			}
		}

		OutResult.MeshCount = OutResult.Meshes.Num();

		const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
		OutResult.JsonPath = FPaths::Combine(
			OutResult.OutputDir,
			FString::Printf(TEXT("T08_Bake_%s_%s%s.json"),
				*SanitizeName(ScopeName),
				*Stamp,
				Options.bApply ? TEXT("") : TEXT("_dryrun")));
		SaveReportJson(OutResult, OutResult.JsonPath);

		OutResult.Message = FString::Printf(
			TEXT("T-08.7 全部展开+烘焙%s：处理 %d 个网格，跳过 %d 个，改动 %d 个。\n允许改写的根：%s\n报告：%s"),
			Options.bApply ? TEXT("（已应用）") : TEXT("（探测，未改动资产）"),
			OutResult.MeshCount,
			OutResult.SkippedCount,
			OutResult.AppliedCount,
			*Options.AllowedWriteRoot,
			*OutResult.JsonPath);
		if (SkippedReasons.Num() > 0)
		{
			OutResult.Message += TEXT("\n跳过明细：\n") + FString::Join(SkippedReasons, TEXT("\n"));
		}
		UE_LOG(LogNibsT08Unwrap, Log, TEXT("[NibsT08] %s"), *OutResult.Message);
	}
}

// ----------------------------------------------------------------------
// 对外入口
// ----------------------------------------------------------------------

FString UNibsT08UnwrapLibrary::GetBakeReportDir()
{
	return GetBakeReportDirInternal();
}

void UNibsT08UnwrapLibrary::OpenBakeReportDir()
{
	const FString Dir = GetBakeReportDirInternal();
	IFileManager::Get().MakeDirectory(*Dir, true);
	FPlatformProcess::ExploreFolder(*Dir);
}

bool UNibsT08UnwrapLibrary::BakeUVAndColors(const FString& AssetPath, const FNibsT08BakeOptions& Options, FNibsT08BakeResult& OutResult)
{
	TArray<FString> AssetPaths;
	AssetPaths.Add(AssetPath);
	RunBatch(AssetPaths, FPaths::GetBaseFilename(AssetPath), Options, OutResult);
	return OutResult.MeshCount > 0;
}

bool UNibsT08UnwrapLibrary::BakeUVAndColorsForContentPath(const FString& RootPath, const FNibsT08BakeOptions& Options, FNibsT08BakeResult& OutResult)
{
	TArray<FString> AssetPaths = CollectMeshPaths(RootPath);
	if (AssetPaths.Num() == 0)
	{
		OutResult = FNibsT08BakeResult();
		OutResult.OutputDir = ResolveOutputDir(Options);
		OutResult.Message = FString::Printf(TEXT("目录下没有骨骼网格：%s"), *RootPath);
		return false;
	}

	AssetPaths.Sort();
	RunBatch(AssetPaths, FPaths::GetCleanFilename(RootPath), Options, OutResult);
	return OutResult.MeshCount > 0;
}

// ----------------------------------------------------------------------
// 划槽预览 / 色板读取（只读，供面板取色器使用）
// ----------------------------------------------------------------------

namespace
{
	bool LoadMeshSamplerForPreview(
		USkeletalMesh* Mesh,
		FPaletteSampler& OutSampler,
		FString& OutPaletteName,
		int32& OutLOD,
		FMeshDescription*& OutDescription,
		FString& OutFail)
	{
		TArray<UMaterialInterface*> SlotMaterials;
		TArray<FName> SlotNameList;
		for (const FSkeletalMaterial& Material : Mesh->GetMaterials())
		{
			SlotMaterials.Add(Material.MaterialInterface.Get());
			SlotNameList.Add(Material.MaterialSlotName);
		}
		FSlotInfo SlotInfo;
		CollectSlotInfo(SlotMaterials, SlotNameList, SlotInfo);
		if (!PickPalette(FNibsT08AuditOptions(), SlotInfo.Textures, OutSampler, OutPaletteName))
		{
			OutFail = TEXT("网格自带材质里没有可读的底色贴图（调色板/BaseColor）");
			return false;
		}
		OutLOD = INDEX_NONE;
		for (int32 LODIndex = 0; LODIndex < Mesh->GetLODNum(); ++LODIndex)
		{
			if (Mesh->GetMeshDescription(LODIndex))
			{
				OutLOD = LODIndex;
				break;
			}
		}
		if (OutLOD == INDEX_NONE)
		{
			OutSampler.Shutdown();
			OutFail = TEXT("网格没有可编辑的网格描述");
			return false;
		}
		OutDescription = Mesh->GetMeshDescription(OutLOD);
		if (!OutDescription)
		{
			OutSampler.Shutdown();
			OutFail = TEXT("取不到网格描述");
			return false;
		}
		return true;
	}
}

bool UNibsT08UnwrapLibrary::PreviewSpecialZone(const FString& AssetPath, const FNibsT08BakeOptions& Options, FNibsT08EffectPreview& OutPreview)
{
	OutPreview = FNibsT08EffectPreview();
	USkeletalMesh* Mesh = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPath));
	if (!Mesh)
	{
		OutPreview.Message = TEXT("只支持 SkeletalMesh");
		return false;
	}

	FPaletteSampler Sampler;
	FString PaletteName;
	int32 WorkLOD = INDEX_NONE;
	FMeshDescription* MeshDescription = nullptr;
	FString Fail;
	if (!LoadMeshSamplerForPreview(Mesh, Sampler, PaletteName, WorkLOD, MeshDescription, Fail))
	{
		OutPreview.Message = Fail;
		return false;
	}
	OutPreview.PaletteTexture = PaletteName;

	FCornerData Corners;
	if (!GatherCorners(*MeshDescription, Corners, Fail))
	{
		Sampler.Shutdown();
		OutPreview.Message = Fail;
		return false;
	}

	FEffectZoneResult Zone;
	ClassifyEffectZone(*MeshDescription, Corners, Sampler, Options, Zone);
	Sampler.Shutdown();

	OutPreview.EffectFaces = Zone.EffectFaces;
	OutPreview.BaseFaces = Zone.BaseFaces;
	OutPreview.TotalFaces = Zone.EffectFaces + Zone.BaseFaces;
	FString CountText;
	for (int32 Index = 0; Index < Zone.RequestedHexes.Num(); ++Index)
	{
		const int32 Count = Zone.RequestedFaceCounts.IsValidIndex(Index) ? Zone.RequestedFaceCounts[Index] : 0;
		if (Count > 0)
		{
			OutPreview.MatchedColors.Add(Zone.RequestedHexes[Index]);
			OutPreview.MatchedColorFaces.Add(Count);
			CountText += FString::Printf(TEXT("%s=%d 面 "), *Zone.RequestedHexes[Index], Count);
		}
		else
		{
			OutPreview.MissingColors.Add(Zone.RequestedHexes[Index]);
		}
	}
	OutPreview.bValid = true;
	OutPreview.Message = FString::Printf(
		TEXT("%s：换皮槽 %d 面 / 本体槽 %d 面（共 %d 面）"),
		*FPaths::GetBaseFilename(AssetPath), OutPreview.EffectFaces, OutPreview.BaseFaces, OutPreview.TotalFaces);
	if (!CountText.IsEmpty())
	{
		OutPreview.Message += TEXT("；") + CountText;
	}
	if (OutPreview.MissingColors.Num() > 0)
	{
		OutPreview.Message += FString::Printf(TEXT("；未命中色：%s"), *FString::Join(OutPreview.MissingColors, TEXT(", ")));
	}
	return true;
}

bool UNibsT08UnwrapLibrary::CollectPaletteSwatches(const FString& AssetPath, int32 MaxSwatches, TArray<FString>& OutHexes, TArray<int32>& OutFaceCounts)
{
	OutHexes.Reset();
	OutFaceCounts.Reset();
	USkeletalMesh* Mesh = Cast<USkeletalMesh>(LoadObject<UObject>(nullptr, *AssetPath));
	if (!Mesh)
	{
		return false;
	}

	FPaletteSampler Sampler;
	FString PaletteName;
	int32 WorkLOD = INDEX_NONE;
	FMeshDescription* MeshDescription = nullptr;
	FString Fail;
	if (!LoadMeshSamplerForPreview(Mesh, Sampler, PaletteName, WorkLOD, MeshDescription, Fail))
	{
		UE_LOG(LogNibsT08Unwrap, Warning, TEXT("[NibsT08] 读取色板失败 %s：%s"), *AssetPath, *Fail);
		return false;
	}

	// 在底色贴图上均匀采样，归并出主要色块
	TArray<FColor> Distinct;
	TArray<int32> SampleCounts;
	const int32 Grid = 96;
	for (int32 Y = 0; Y < Grid; ++Y)
	{
		for (int32 X = 0; X < Grid; ++X)
		{
			const FVector2f UV((X + 0.5f) / Grid, (Y + 0.5f) / Grid);
			const FColor Sample = Sampler.SampleUV(UV);
			int32 Index = FindExistingColor(Distinct, Sample, 4);
			if (Index == INDEX_NONE)
			{
				Index = Distinct.Add(Sample);
				SampleCounts.Add(1);
			}
			else
			{
				++SampleCounts[Index];
			}
		}
	}

	// 每个色块在旧 UV 上占多少面（决策参考：要换掉的主色通常面数最多）
	TArray<int32> FaceCounts;
	FaceCounts.Init(0, Distinct.Num());
	FCornerData Corners;
	if (GatherCorners(*MeshDescription, Corners, Fail))
	{
		for (int32 Tri = 0; Tri < Corners.TriangleCount; ++Tri)
		{
			const int32 Base = Tri * 3;
			if (!Corners.OldUVs.IsValidIndex(Base + 2))
			{
				continue;
			}
			const FVector2f Center = (Corners.OldUVs[Base + 0] + Corners.OldUVs[Base + 1] + Corners.OldUVs[Base + 2]) / 3.f;
			const FColor Sample = Sampler.SampleUV(Center);
			int32 Best = INDEX_NONE;
			int32 BestDelta = MAX_int32;
			for (int32 Index = 0; Index < Distinct.Num(); ++Index)
			{
				const int32 Delta = MaxChannelDelta(Distinct[Index], Sample);
				if (Delta < BestDelta)
				{
					BestDelta = Delta;
					Best = Index;
				}
			}
			if (Best != INDEX_NONE)
			{
				++FaceCounts[Best];
			}
		}
	}
	Sampler.Shutdown();

	TArray<int32> Order;
	Order.Reserve(Distinct.Num());
	for (int32 Index = 0; Index < Distinct.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.Sort([&FaceCounts, &SampleCounts](int32 A, int32 B)
	{
		if (FaceCounts[A] != FaceCounts[B])
		{
			return FaceCounts[A] > FaceCounts[B];
		}
		return SampleCounts[A] > SampleCounts[B];
	});
	const int32 Limit = FMath::Clamp(MaxSwatches <= 0 ? 32 : MaxSwatches, 1, 64);
	for (int32 Index = 0; Index < Order.Num() && OutHexes.Num() < Limit; ++Index)
	{
		const int32 Pick = Order[Index];
		OutHexes.Add(ColorToHex(Distinct[Pick]));
		OutFaceCounts.Add(FaceCounts[Pick]);
	}
	return OutHexes.Num() > 0;
}

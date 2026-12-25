#include "MassBattleSingleTurretEditor.h"
#include "MBSTSingleTurretEditorLibrary.h"
#include "MBSTSingleTurretToolset.h"
#include "MBSTSingleTurretAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MeshDescription.h"
#include "MeshUtilities.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "SkeletalMeshAttributes.h"
#include "StaticMeshAttributes.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

DEFINE_LOG_CATEGORY(LogMassBattleSingleTurretEditor);

void FMassBattleSingleTurretEditorModule::StartupModule()
{
    UToolsetRegistry::RegisterToolsetClass(UMBSTSingleTurretToolset::StaticClass());
}

void FMassBattleSingleTurretEditorModule::ShutdownModule()
{
    UToolsetRegistry::UnregisterToolsetClass(UMBSTSingleTurretToolset::StaticClass());
}

FString UMBSTSingleTurretToolset::InspectMeshLOD0(UStaticMesh* Mesh)
{
    if (!IsValid(Mesh) || Mesh->GetNumSourceModels() == 0)
    {
        return TEXT("Invalid mesh or missing source LOD.");
    }
    const FMeshDescription* Description = Mesh->GetMeshDescription(0);
    if (!Description)
    {
        return TEXT("Source mesh description is unavailable.");
    }
    const FStaticMeshSourceModel& Source = Mesh->GetSourceModel(0);
    return FString::Printf(TEXT("{\"source_triangles\":%d,\"render_triangles\":%d,\"remove_degenerates\":%s,\"reduction_active\":%s,\"triangle_fraction\":%.6f}"),
        Description->Triangles().Num(), Mesh->GetNumTriangles(0), Source.BuildSettings.bRemoveDegenerates ? TEXT("true") : TEXT("false"),
        Mesh->IsReductionActive(0) ? TEXT("true") : TEXT("false"), Source.ReductionSettings.PercentTriangles);
}

UStaticMesh* UMBSTSingleTurretToolset::CaptureSourceReference(USkeletalMesh* SourceSkeleton, const FString& PackageName)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!IsValid(SourceSkeleton) || !World || !FPackageName::IsValidLongPackageName(PackageName, PackageName.StartsWith(TEXT("/Temp/")))) return nullptr;
    FActorSpawnParameters Parameters;
    Parameters.ObjectFlags = RF_Transient;
    AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
    if (!Actor) return nullptr;
    ON_SCOPE_EXIT { World->DestroyActor(Actor); };
    USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor, NAME_None, RF_Transient);
    Actor->SetRootComponent(Component);
    Component->SetSkeletalMeshAsset(SourceSkeleton);
    Component->RegisterComponent();
    Component->RefreshBoneTransforms();
    TArray<UMeshComponent*> Components = { Component };
    return FModuleManager::LoadModuleChecked<IMeshUtilities>(TEXT("MeshUtilities"))
        .ConvertMeshesToStaticMesh(Components, FTransform::Identity, PackageName);
}

static FString RestoreGeometry(UMBSTSingleTurretAsset* Layout, UStaticMesh* SourceMesh,
    USkeletalMesh* SourceSkeleton, FName TurretBone, FName BarrelBone, bool bPreserveRendererMaterials, bool& bUpdated);

FString UMBSTSingleTurretToolset::RestoreRigidSourceGeometry(
    UMBSTSingleTurretAsset* Layout, UStaticMesh* SourceMesh, USkeletalMesh* SourceSkeleton,
    FName TurretBone, FName BarrelBone)
{
    bool bUpdated = false;
    return RestoreGeometry(Layout, SourceMesh, SourceSkeleton, TurretBone, BarrelBone, false, bUpdated);
}

static FString RestoreGeometry(UMBSTSingleTurretAsset* Layout, UStaticMesh* SourceMesh,
    USkeletalMesh* SourceSkeleton, FName TurretBone, FName BarrelBone, bool bPreserveRendererMaterials, bool& bUpdated)
{
    UStaticMesh* TargetMesh = IsValid(Layout) ? Layout->ArticulatedMesh.Get() : nullptr;
    if (!IsValid(TargetMesh) || !IsValid(SourceMesh) || !IsValid(SourceSkeleton) ||
        TargetMesh == SourceMesh || TurretBone.IsNone() || BarrelBone.IsNone())
    {
        return TEXT("Invalid source, target, or articulation bones.");
    }
    if (Layout->bBodyUsesVAT)
    {
        return TEXT("Body VAT requires its existing baked mesh.");
    }

    FMeshDescription FullMesh;
    const FMeshDescription* SkinMesh = SourceSkeleton->GetMeshDescription(0);
    const FMeshDescription* ExistingMesh = TargetMesh->GetMeshDescription(0);
    if (!SourceMesh->CloneMeshDescription(0, FullMesh) || !SkinMesh || !ExistingMesh)
    {
        return TEXT("Source geometry, skin, or target geometry is unavailable.");
    }

    const FSkeletalMeshConstAttributes SkinAttributes(*SkinMesh);
    const auto SkinPositions = SkinAttributes.GetVertexPositions();
    const auto SkinWeights = SkinAttributes.GetVertexSkinWeights();
    const auto BoneNames = SkinAttributes.GetBoneNames();
    const auto BoneParents = SkinAttributes.GetBoneParentIndices();
    if (!SkinWeights.IsValid() || !BoneNames.IsValid() || !BoneParents.IsValid())
    {
        return TEXT("Source skin weights or bone hierarchy are unavailable.");
    }

    struct FSourcePoint { FVector3f Position; uint8 Group; };
    TMultiMap<FIntVector, FSourcePoint> Points;
    constexpr float Tolerance = 0.001f;
    auto Cell = [](const FVector3f& Position)
    {
        return FIntVector(FMath::RoundToInt(Position.X / Tolerance),
            FMath::RoundToInt(Position.Y / Tolerance), FMath::RoundToInt(Position.Z / Tolerance));
    };
    bool bFoundTurret = false;
    bool bFoundBarrel = false;
    for (const FVertexID Vertex : SkinMesh->Vertices().GetElementIDs())
    {
        const auto Weights = SkinWeights.Get(Vertex);
        if (Weights.Num() <= 0)
        {
            continue;
        }
        int32 Bone = Weights[0].GetBoneIndex();
        float BestWeight = Weights[0].GetWeight();
        for (int32 WIdx = 1; WIdx < Weights.Num(); ++WIdx)
        {
            if (Weights[WIdx].GetWeight() > BestWeight)
            {
                BestWeight = Weights[WIdx].GetWeight();
                Bone = Weights[WIdx].GetBoneIndex();
            }
        }
        uint8 Group = 0;
        while (Bone != INDEX_NONE)
        {
            if (!SkinAttributes.IsBoneValid(FBoneID(Bone)))
            {
                return TEXT("Source skin references an invalid bone.");
            }
            const FName Name = BoneNames[FBoneID(Bone)];
            if (Name == BarrelBone) { Group = 2; bFoundBarrel = true; }
            if (Name == TurretBone) { if (Group == 0) Group = 1; bFoundTurret = true; break; }
            Bone = BoneParents[FBoneID(Bone)];
        }
        const FVector3f Position = SkinPositions[Vertex];
        Points.Add(Cell(Position), { Position, Group });
    }
    if (!bFoundTurret || !bFoundBarrel)
    {
        return TEXT("Source skin does not contain both articulated bone groups.");
    }

    auto FindGroup = [&](const FVector3f& Position, uint8& OutGroup)
    {
        const FIntVector Center = Cell(Position);
        int32 Found = INDEX_NONE;
        TArray<FSourcePoint> Candidates;
        for (int32 X = -1; X <= 1; ++X)
        for (int32 Y = -1; Y <= 1; ++Y)
        for (int32 Z = -1; Z <= 1; ++Z)
        {
            Candidates.Reset();
            Points.MultiFind(Center + FIntVector(X, Y, Z), Candidates);
            for (const FSourcePoint& Candidate : Candidates)
            {
                if ((Candidate.Position - Position).SizeSquared() <= Tolerance * Tolerance)
                {
                    if (Found != INDEX_NONE && Found != Candidate.Group) return false;
                    Found = Candidate.Group;
                }
            }
        }
        if (Found == INDEX_NONE) return false;
        OutGroup = static_cast<uint8>(Found);
        return true;
    };
    auto ColorForGroup = [](uint8 Group)
    {
        return Group == 2 ? FVector4f(1, 1, 0, 1) :
            Group == 1 ? FVector4f(1, 0, 0, 0) : FVector4f(0, 0, 0, 0);
    };

    FStaticMeshAttributes FullAttributes(FullMesh);
    const auto FullPositions = FullAttributes.GetVertexPositions();
    auto FullColors = FullAttributes.GetVertexInstanceColors();
    auto FullSlots = FullAttributes.GetPolygonGroupMaterialSlotNames();
    const auto& SourceMaterials = SourceMesh->GetStaticMaterials();
    const auto& TargetMaterials = TargetMesh->GetStaticMaterials();
    if (!FullColors.IsValid() || !FullSlots.IsValid() || SourceMaterials.Num() != TargetMaterials.Num() ||
        FullMesh.PolygonGroups().Num() != ExistingMesh->PolygonGroups().Num())
    {
        return TEXT("Source colors or material slots cannot be preserved.");
    }
    TArray<FMeshSectionInfo> Sections;
    for (const FPolygonGroupID Group : FullMesh.PolygonGroups().GetElementIDs())
    {
        const int32 SectionIndex = Sections.Num();
        const int32 Index = SourceMesh->GetSectionInfoMap().Get(0, SectionIndex).MaterialIndex;
        if (!SourceMaterials.IsValidIndex(Index) || !TargetMaterials.IsValidIndex(Index) ||
            (!bPreserveRendererMaterials && SourceMaterials[Index].MaterialInterface != TargetMaterials[Index].MaterialInterface))
        {
            return TEXT("Source and target material slots do not match.");
        }
        FullSlots[Group] = TargetMaterials[Index].ImportedMaterialSlotName.IsNone()
            ? TargetMaterials[Index].MaterialSlotName : TargetMaterials[Index].ImportedMaterialSlotName;
        FMeshSectionInfo Section = TargetMesh->GetSectionInfoMap().Get(0, SectionIndex);
        Section.MaterialIndex = Index;
        Sections.Add(Section);
    }
    for (const FVertexInstanceID Instance : FullMesh.VertexInstances().GetElementIDs())
    {
        uint8 Group = 0;
        if (!FindGroup(FullPositions[FullMesh.GetVertexInstanceVertex(Instance)], Group))
        {
            return TEXT("A source vertex has no unique rigid articulation group.");
        }
        FullColors[Instance] = ColorForGroup(Group);
    }

    const FStaticMeshConstAttributes ExistingAttributes(*ExistingMesh);
    const auto ExistingPositions = ExistingAttributes.GetVertexPositions();
    const auto ExistingColors = ExistingAttributes.GetVertexInstanceColors();
    int32 VerifiedInstances = 0;
    int32 CorrectedInstances = 0;
    if (!ExistingColors.IsValid())
    {
        return TEXT("Target articulation colors are unavailable.");
    }
    for (const FVertexInstanceID Instance : ExistingMesh->VertexInstances().GetElementIDs())
    {
        uint8 Group = 0;
        if (FindGroup(ExistingPositions[ExistingMesh->GetVertexInstanceVertex(Instance)], Group))
        {
            if (!ExistingColors[Instance].Equals(ColorForGroup(Group), 0.001f))
            {
                ++CorrectedInstances;
            }
            ++VerifiedInstances;
        }
    }
    if (VerifiedInstances == 0)
    {
        return TEXT("No target articulation vertices matched the source skin.");
    }

    const int32 TriangleCount = FullMesh.Triangles().Num();
    TargetMesh->Modify();
    TargetMesh->CreateMeshDescription(0, MoveTemp(FullMesh));
    TargetMesh->CommitMeshDescription(0);
    for (int32 Index = 0; Index < Sections.Num(); ++Index)
    {
        TargetMesh->GetSectionInfoMap().Set(0, Index, Sections[Index]);
    }
    TargetMesh->Build(false);
    TargetMesh->PostEditChange();
    TargetMesh->MarkPackageDirty();
    bUpdated = true;
    return FString::Printf(TEXT("Restored %d source triangles; checked %d existing articulation vertices and corrected %d groups."),
        TriangleCount, VerifiedInstances, CorrectedInstances);
}

bool UMBSTSingleTurretToolset::AlignLayoutFromSourceSkeleton(
    UMBSTSingleTurretAsset* Layout,
    USkeletalMesh* SourceMesh,
    FName TurretBone,
    FName BarrelBone,
    FName MuzzleBone,
    FString& OutMessage)
{
    return UMBSTSingleTurretEditorLibrary::AlignLayoutFromSourceSkeleton(
        Layout, SourceMesh, TurretBone, BarrelBone, MuzzleBone, OutMessage);
}

bool UMBSTSingleTurretToolset::AlignLayoutFromSourcePositions(
    UMBSTSingleTurretAsset* Layout,
    FVector TurretPosition,
    FVector BarrelPosition,
    FVector MuzzlePosition,
    FString& OutMessage)
{
    return UMBSTSingleTurretEditorLibrary::AlignLayoutFromSourcePositions(
        Layout, TurretPosition, BarrelPosition, MuzzlePosition, OutMessage);
}

bool UMBSTSingleTurretToolset::ConfigureMaterialFromLayout(
    UMaterialInstanceConstant* MaterialInstance,
    UMBSTSingleTurretAsset* Layout,
    FString& OutMessage)
{
    return UMBSTSingleTurretEditorLibrary::ConfigureArticulationMaterialInstance(
        MaterialInstance, Layout, OutMessage);
}

IMPLEMENT_MODULE(FMassBattleSingleTurretEditorModule, MassBattleSingleTurretEditor)

bool UMBSTSingleTurretEditorLibrary::RefreshRigidGeometry(UMBSTSingleTurretAsset* Layout,
    USkeletalMesh* Skeleton, FString& OutMessage)
{
    if (!IsValid(Layout) || !IsValid(Skeleton))
    {
        OutMessage = TEXT("Valid Layout and Skeleton are required.");
        return false;
    }
    const FReferenceSkeleton& RefSkel = Skeleton->GetRefSkeleton();
    const FName Turret = RefSkel.FindBoneIndex(TEXT("Turret_Yaw")) != INDEX_NONE ? FName(TEXT("Turret_Yaw")) : FName(TEXT("Traverse"));
    const FName Barrel = RefSkel.FindBoneIndex(TEXT("Gun_Pitch")) != INDEX_NONE ? FName(TEXT("Gun_Pitch")) : FName(TEXT("Elevation"));
    const FName Muzzle(TEXT("FX_Muzzle"));
    for (const FName Bone : {Turret, Barrel, Muzzle})
    {
        if (RefSkel.FindBoneIndex(Bone) == INDEX_NONE)
        {
            OutMessage = TEXT("Rigid layout is missing reference bone ") + Bone.ToString();
            return false;
        }
    }
    const FString Package = TEXT("/Temp/Reference_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UStaticMesh* Reference = UMBSTSingleTurretToolset::CaptureSourceReference(Skeleton, Package);
    if (!Reference)
    {
        OutMessage = TEXT("UE could not convert the source reference pose.");
        return false;
    }
    ON_SCOPE_EXIT
    {
        FAssetRegistryModule::AssetDeleted(Reference);
        Reference->ClearFlags(RF_Public | RF_Standalone);
        Reference->GetOutermost()->SetDirtyFlag(false);
    };
    bool bUpdated = false;
    OutMessage = RestoreGeometry(Layout, Reference, Skeleton, Turret, Barrel, true, bUpdated);
    return bUpdated && AlignLayoutFromSourceSkeleton(Layout, Skeleton, Turret, Barrel, Muzzle, OutMessage);
}

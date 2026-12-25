#include "MBSTSingleTurretEditorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DataAssets/MassBattleAgentConfigDataAsset.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MBSTSingleTurretAsset.h"
#include "MBSTSingleTurretTypes.h"
#include "Misc/PackageName.h"

bool UMBSTSingleTurretEditorLibrary::BakeExportedLayout(UMassBattleAgentConfigDataAsset* Unit,
    UStaticMesh* Mesh, float Scale, TArray<UObject*>& OutAssets, FString& OutMessage)
{
    OutMessage.Reset();
    if (!Unit || !Mesh || !FMath::IsFinite(Scale) || Scale <= 0.0f)
    {
        OutMessage = TEXT("A Unit, a baked mesh and a positive render scale are required.");
        return false;
    }

    FInstancedStruct* Fragment = Unit->ExtraData.MutableSharedFragments.FindByPredicate(
        [](const FInstancedStruct& Entry) { return Entry.GetScriptStruct() == FMBSTSingleTurretShared::StaticStruct(); });
    FMBSTSingleTurretShared* Shared = Fragment ? Fragment->GetMutablePtr<FMBSTSingleTurretShared>() : nullptr;
    UMBSTSingleTurretAsset* Source = Shared ? Shared->Layout.Get() : nullptr;
    if (!Source)
    {
        return true;
    }

    const FString Folder = FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName());
    FString Stem = Mesh->GetName();
    Stem.RemoveFromEnd(TEXT("_BakedScaleMesh"));
    const auto FindOrDuplicate = [&](UObject* Original, const FString& Name) -> UObject*
    {
        const FString Package = Folder / Name;
        if (UObject* Existing = LoadObject<UObject>(nullptr, *(Package + TEXT(".") + Name), nullptr, LOAD_NoWarn))
        {
            return Existing;
        }
        UObject* Asset = DuplicateObject<UObject>(Original, CreatePackage(*Package), FName(*Name));
        Asset->SetFlags(RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(Asset);
        return Asset;
    };

    UMBSTSingleTurretAsset* Layout = Cast<UMBSTSingleTurretAsset>(
        FindOrDuplicate(Source, Stem + TEXT("_BakedScaleTurretLayout")));
    if (!Layout)
    {
        OutMessage = TEXT("Unable to create the baked turret layout.");
        return false;
    }

    const bool bAlreadyBakedLayout = (Layout == Source);
    Layout->Modify();
    if (!bAlreadyBakedLayout)
    {
        UEngine::CopyPropertiesForUnrelatedObjects(Source, Layout);
        Layout->TurretPivotObjectSpace *= Scale;
        Layout->BarrelPivotObjectSpace *= Scale;
        Layout->MuzzleTransformObjectSpace.ScaleTranslation(FVector3f(Scale));
        Layout->MaximumRecoilDistance *= Scale;
        for (FVector3f& Offset : Layout->SalvoMuzzleOffsets)
        {
            Offset *= Scale;
        }
    }
    Layout->ArticulatedMesh = Mesh;

    for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
    {
        UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(Mesh->GetMaterial(Slot));
        FLinearColor Pivot;
        if (!Material || !Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("MBST_TurretPivot")), Pivot))
        {
            continue;
        }
        if (!Material->GetOutermost()->GetName().StartsWith(Folder / (Stem + TEXT("_BakedScaleMaterial_"))))
        {
            Material = Cast<UMaterialInstanceConstant>(FindOrDuplicate(Material,
                Stem + FString::Printf(TEXT("_BakedScaleTurretMaterial_%d"), Slot)));
            Mesh->SetMaterial(Slot, Material);
        }
        if (!ConfigureArticulationMaterialInstance(Material, Layout, OutMessage))
        {
            return false;
        }
        OutAssets.AddUnique(Material);
    }

    Layout->PostEditChange();
    Layout->MarkPackageDirty();
    Shared->Layout = Layout;
    OutAssets.AddUnique(Layout);
    return true;
}

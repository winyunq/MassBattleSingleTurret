#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "MBSTSingleTurretToolset.generated.h"

class UMBSTSingleTurretAsset;
class UMaterialInstanceConstant;
class USkeletalMesh;
class UStaticMesh;

UCLASS()
class UMBSTSingleTurretToolset : public UToolsetDefinition
{
    GENERATED_BODY()

public:
    /** Read the source and rendered triangle counts of an articulated mesh. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static FString InspectMeshLOD0(UStaticMesh* Mesh);

    /** Capture a skeletal reference pose using the engine's static-mesh conversion. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static UStaticMesh* CaptureSourceReference(USkeletalMesh* SourceSkeleton, const FString& PackageName);

    /** Restore a rigid single-turret mesh from its full source geometry and source skin. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static FString RestoreRigidSourceGeometry(
        UMBSTSingleTurretAsset* Layout,
        UStaticMesh* SourceMesh,
        USkeletalMesh* SourceSkeleton,
        FName TurretBone,
        FName BarrelBone);

    /** Align a single-turret layout and its existing sockets with named source bones. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static bool AlignLayoutFromSourceSkeleton(
        UMBSTSingleTurretAsset* Layout,
        USkeletalMesh* SourceMesh,
        FName TurretBone,
        FName BarrelBone,
        FName MuzzleBone,
        FString& OutMessage);

    /** Align a layout and its existing sockets with source node positions in Unreal space. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static bool AlignLayoutFromSourcePositions(
        UMBSTSingleTurretAsset* Layout,
        FVector TurretPosition,
        FVector BarrelPosition,
        FVector MuzzlePosition,
        FString& OutMessage);

    /** Apply the existing single-turret layout to one material instance. */
    UFUNCTION(meta = (AICallable), Category = "MassBattle|SingleTurret")
    static bool ConfigureMaterialFromLayout(
        UMaterialInstanceConstant* MaterialInstance,
        UMBSTSingleTurretAsset* Layout,
        FString& OutMessage);
};

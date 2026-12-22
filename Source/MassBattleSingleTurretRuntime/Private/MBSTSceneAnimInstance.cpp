#include "MBSTSceneAnimInstance.h"
#include "Animation/AnimSingleNodeInstanceProxy.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/MassBattleAgentComponent.h"
#include "Engine/SkeletalMesh.h"
#include "MBSTSingleTurretBlueprintLibrary.h"
#include "MBSTSingleTurretAsset.h"
#include "MassAPISubsystem.h"

namespace
{
struct FScenePoseProxy final : FAnimSingleNodeInstanceProxy
{
	using FAnimSingleNodeInstanceProxy::FAnimSingleNodeInstanceProxy;

	struct FTarget
	{
		int32 Index;
		FTransform ComponentSpace;
	};
	TArray<FTarget, TInlineAllocator<2>> Targets;

	virtual void PreUpdate(UAnimInstance* Instance, float Delta) override
	{
		FAnimSingleNodeInstanceProxy::PreUpdate(Instance, Delta);
		Targets.Reset();
		const auto* Mesh = Instance->GetSkelMeshComponent();
		const auto* Binding = Cast<UMassBattleAgentComponent>(Mesh->GetOwner()->GetRootComponent());
		auto* API = UMassAPISubsystem::GetPtr(Instance);
		if (!Binding || !API || !API->IsValid(Binding->GetEntityHandle())) return;
		const auto Entity = Binding->GetEntityHandle();
		const auto* Shared = API->GetSharedFragmentPtr<FMBSTSingleTurretShared>(Entity);
		FMBSTSingleTurretPose Pose;
		if (!Shared || !Shared->Layout || !UMBSTSingleTurretBlueprintLibrary::GetSingleTurretPose(Instance, Entity, Pose)) return;

		const auto& Ref = Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
		const FTransform MeshToActor = Mesh->GetComponentTransform().GetRelativeTransform(Binding->GetComponentTransform());
		auto Add = [&](FName Bone, FName Alternate, const FVector& Pivot, const FTransform& World)
		{
			int32 Index = Ref.FindBoneIndex(Bone);
			if (Index == INDEX_NONE) Index = Ref.FindBoneIndex(Alternate);
			if (Index == INDEX_NONE) return;
			const FTransform Rest = FAnimationRuntime::GetComponentSpaceTransform(Ref, Ref.GetRefBonePose(), Index);
			const FTransform Local = (Rest * MeshToActor).GetRelativeTransform(FTransform(Pivot));
			Targets.Add(FTarget{Index, (Local * World).GetRelativeTransform(Mesh->GetComponentTransform())});
		};
		Add(TEXT("Traverse"), TEXT("Turret_Yaw"), FVector(Shared->Layout->TurretPivotObjectSpace), Pose.TurretPivotWorld);
		Add(TEXT("Elevation"), TEXT("Gun_Pitch"), FVector(Shared->Layout->BarrelPivotObjectSpace), Pose.BarrelPivotWorld);
	}

	virtual bool Evaluate(FPoseContext& Output) override
	{
		const bool Evaluated = FAnimSingleNodeInstanceProxy::Evaluate(Output);
		if (Targets.IsEmpty()) return Evaluated;
		if (!Evaluated) Output.ResetToRefPose();
		const auto& Bones = Output.Pose.GetBoneContainer();
		for (const auto& Target : Targets)
		{
			const auto Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Target.Index));
			if (Bone.GetInt() == INDEX_NONE) continue;
			FCSPose<FCompactPose> ComponentPose;
			ComponentPose.InitPose(Output.Pose);
			const auto Parent = Bones.GetParentBoneIndex(Bone);
			Output.Pose[Bone] = Parent.GetInt() == INDEX_NONE ? Target.ComponentSpace :
				Target.ComponentSpace.GetRelativeTransform(ComponentPose.GetComponentSpaceTransform(Parent));
		}
		return true;
	}
};
}

FAnimInstanceProxy* UMBSTSceneAnimInstance::CreateAnimInstanceProxy()
{
	return new FScenePoseProxy(this);
}

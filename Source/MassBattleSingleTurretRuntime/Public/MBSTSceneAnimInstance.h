#pragma once

#include "Animation/AnimSingleNodeInstance.h"
#include "MBSTSceneAnimInstance.generated.h"

UCLASS(Transient)
class MASSBATTLESINGLETURRETRUNTIME_API UMBSTSceneAnimInstance : public UAnimSingleNodeInstance
{
	GENERATED_BODY()
protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
};

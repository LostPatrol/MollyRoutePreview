// Declare the editor-only route asset commandlet.
#pragma once

#include "Commandlets/Commandlet.h"
#include "RouteAssetAuthor.generated.h"

UCLASS()
class URouteAssetAuthorCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    // Generate route assets or trim their cooked asset registry.
    int32 Main(const FString& Params) override;
};

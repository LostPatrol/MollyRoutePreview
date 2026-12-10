// Declare the editor-only route asset commandlet.
#pragma once

#include "Commandlets/Commandlet.h"
#include "RouteAssetAuthor.generated.h"

UCLASS()
class URouteAssetAuthorCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    // Generate the route assets.
    int32 Main(const FString& Params) override;
};

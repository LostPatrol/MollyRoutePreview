// Author the route geometry, material, and Blueprint used by the runtime.
#include "RouteAssetAuthor.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, FSD, "FSD");

namespace
{
// This namespace is shared by the authoring and runtime asset lookup.
constexpr TCHAR Root[] = TEXT("/Game/MollyRoutePreview/");
// The stock path snapshot has room for sixteen reflected offsets.
constexpr int32 PointCapacity = 16;
// Both meshes use centimeters and point along positive X.
constexpr float NominalLength = 100.0f;

// Create or reopen an owned package by its short asset name.
UPackage* MakePackage(const TCHAR* Name)
{
    return CreatePackage(*(FString(Root) + Name));
}

// Save one asset with its runtime package identity.
bool Save(UObject* Asset)
{
    FAssetRegistryModule::AssetCreated(Asset);
    UPackage* Package = Asset->GetOutermost();
    const FString Path = FPackageName::LongPackageNameToFilename(Package->GetName(), TEXT(".uasset"));
    return UPackage::SavePackage(Package, Asset, RF_Public | RF_Standalone, *Path, GError);
}

// Give the route a teal emissive color with the engine's default depth test.
UMaterial* MakeMaterial()
{
    constexpr TCHAR Name[] = TEXT("M_Route");
    auto* Material = NewObject<UMaterial>(MakePackage(Name), Name, RF_Public | RF_Standalone);
    Material->SetShadingModel(MSM_Unlit);
    Material->TwoSided = true;
    auto* Color = NewObject<UMaterialExpressionConstant3Vector>(Material);
    Color->Constant = FLinearColor(0.04f, 1.20f, 1.65f);
    Material->Expressions.Add(Color);
    Material->EmissiveColor.Expression = Color;
    Material->PostEditChange();
    return Material;
}

// Extrude a convex polygon into a thin prism. The arrow uses two prisms.
void AddPrism(FMeshDescription& Mesh, FPolygonGroupID Group, TArrayView<const FVector2D> Shape, float HalfHeight)
{
    FStaticMeshAttributes Attr(Mesh);
    auto Positions = Attr.GetVertexPositions();
    const int32 Count = Shape.Num();
    TArray<FVertexID> Vertices;
    for (const float Height : {-HalfHeight, HalfHeight})
    {
        for (const FVector2D& Point : Shape)
        {
            const FVertexID Vertex = Mesh.CreateVertex();
            Positions[Vertex] = FVector(Point.X, Point.Y, Height);
            Vertices.Add(Vertex);
        }
    }
    // Create independent corners so Unreal can recompute hard edges.
    const auto Triangle = [&](int32 A, int32 B, int32 C)
    {
        const FVertexInstanceID Instances[] = {
            Mesh.CreateVertexInstance(Vertices[A]), Mesh.CreateVertexInstance(Vertices[B]),
            Mesh.CreateVertexInstance(Vertices[C])
        };
        Mesh.CreatePolygon(Group, MakeArrayView(Instances));
    };
    for (int32 I = 1; I + 1 < Count; ++I)
    {
        Triangle(0, I + 1, I);
        Triangle(Count, Count + I, Count + I + 1);
    }
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 Next = (I + 1) % Count;
        Triangle(I, Next, Count + Next);
        Triangle(I, Count + Next, Count + I);
    }
}

// Build either a scanner strip or a lightweight solid arrow.
UStaticMesh* MakeMesh(const TCHAR* Name, UMaterial* Material, bool Arrow)
{
    auto* Asset = NewObject<UStaticMesh>(MakePackage(Name), Name, RF_Public | RF_Standalone);
    FMeshDescription Mesh;
    FStaticMeshAttributes Attr(Mesh);
    Attr.Register();
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    const FName Slot(TEXT("Route"));
    Attr.GetPolygonGroupMaterialSlotNames()[Group] = Slot;
    Asset->GetStaticMaterials().Add(FStaticMaterial(Material, Slot, Slot));
    if (Arrow)
    {
        const FVector2D Shaft[] = {{-46.f,-4.f}, {8.f,-4.f}, {8.f,4.f}, {-46.f,4.f}};
        const FVector2D Head[] = {{8.f,-15.f}, {NominalLength / 2.f,0.f}, {8.f,15.f}};
        AddPrism(Mesh, Group, MakeArrayView(Shaft), 2.f);
        AddPrism(Mesh, Group, MakeArrayView(Head), 2.f);
    }
    else
    {
        const FVector2D Strip[] = {{0.f,-2.5f}, {NominalLength,-2.5f}, {NominalLength,2.5f}, {0.f,2.5f}};
        AddPrism(Mesh, Group, MakeArrayView(Strip), 2.5f);
    }
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bBuildSimpleCollision = false;
    const TArray<const FMeshDescription*> LodMeshes{&Mesh};
    return Asset->BuildFromMeshDescriptions(LodMeshes, Params) ? Asset : nullptr;
}

// Give the loader a local actor and a reflected snapshot without a game class override.
UBlueprint* MakeBridge()
{
    constexpr TCHAR Name[] = TEXT("BP_RoutePreview");
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), MakePackage(Name), Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    FEdGraphPinType ObjectType;
    ObjectType.PinCategory = UEdGraphSchema_K2::PC_Object;
    ObjectType.PinSubCategoryObject = UObject::StaticClass();
    FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("SourceMolly"), ObjectType);
    FEdGraphPinType IntType;
    IntType.PinCategory = UEdGraphSchema_K2::PC_Int;
    for (const auto* Field : {TEXT("RouteCount"), TEXT("RouteIndex"), TEXT("RouteState")})
    {
        FBlueprintEditorUtils::AddMemberVariable(BP, Field, IntType);
    }
    FEdGraphPinType VectorType;
    VectorType.PinCategory = UEdGraphSchema_K2::PC_Struct;
    VectorType.PinSubCategoryObject = TBaseStructure<FVector>::Get();
    FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("RouteBase"), VectorType);
    for (int32 Index = 0; Index < PointCapacity; ++Index)
    {
        FBlueprintEditorUtils::AddMemberVariable(BP, *FString::Printf(TEXT("RouteOffset%d"), Index), VectorType);
    }
    auto* Sample = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("ReadMollyRoute"),
        UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(BP, Sample, true, nullptr);
    FKismetEditorUtilities::CompileBlueprint(BP);
    return BP->Status == BS_Error ? nullptr : BP;
}

// Keep the shipped registry limited to the generated assets.
bool FilterRegistry(const FString& Input, const FString& Output)
{
    FAssetRegistryState Registry;
    TUniquePtr<FArchive> From(IFileManager::Get().CreateFileReader(*Input));
    if (!From || !Registry.Load(*From)) return false;
    TSet<FName> Packages;
    for (const auto* Name : {TEXT("M_Route"), TEXT("SM_RouteStrip"), TEXT("SM_RouteArrow"), TEXT("BP_RoutePreview")})
    {
        Packages.Add(FName(*(FString(Root) + Name)));
    }
    FAssetRegistrySerializationOptions Options;
    Options.bSerializeAssetRegistry = true;
    Options.bSerializePackageData = true;
    Registry.PruneAssetData(Packages, {}, Options);
    TUniquePtr<FArchive> To(IFileManager::Get().CreateFileWriter(*Output));
    return To && Registry.GetNumAssets() >= Packages.Num() && Registry.Save(*To, Options);
}
}

// Produce the four owned assets, or filter the registry after cooking.
int32 URouteAssetAuthorCommandlet::Main(const FString& Params)
{
    FString Input, Output;
    if (FParse::Value(*Params, TEXT("RegistryInput="), Input) && FParse::Value(*Params, TEXT("RegistryOutput="), Output))
        return FilterRegistry(Input, Output) ? 0 : 1;
    auto* Material = MakeMaterial();
    auto* Strip = MakeMesh(TEXT("SM_RouteStrip"), Material, false);
    auto* Arrow = MakeMesh(TEXT("SM_RouteArrow"), Material, true);
    auto* Bridge = MakeBridge();
    return Strip && Arrow && Bridge && Save(Material) && Save(Strip) && Save(Arrow) && Save(Bridge) ? 0 : 1;
}

// Author the route geometry, material, and Blueprint used by the runtime.
#include "RouteAssetAuthor.h"
#include "AssetRegistry/AssetRegistryModule.h"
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
// Keep the scanner line thick enough to resolve at the map's default zoom.
constexpr float StripHalfWidth = 18.0f;
constexpr float StripHalfHeight = 12.0f;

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

// Match the scanner's BaseColor capture while keeping cave arrows emissive.
UMaterial* MakeMaterial(const TCHAR* Name, bool Scanner)
{
    auto* Material = NewObject<UMaterial>(MakePackage(Name), Name, RF_Public | RF_Standalone);
    Material->TwoSided = true;
    auto* Color = NewObject<UMaterialExpressionConstant3Vector>(Material);
    Material->Expressions.Add(Color);
    if (Scanner)
    {
        Material->SetShadingModel(MSM_DefaultLit);
        Color->Constant = FLinearColor(0.025f, 0.85f, 1.0f);
        Material->BaseColor.Expression = Color;
    }
    else
    {
        Material->SetShadingModel(MSM_Unlit);
        Color->Constant = FLinearColor(0.04f, 1.20f, 1.65f);
        Material->EmissiveColor.Expression = Color;
    }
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
        const FVector2D Strip[] = {{0.f,-StripHalfWidth}, {NominalLength,-StripHalfWidth},
            {NominalLength,StripHalfWidth}, {0.f,StripHalfWidth}};
        AddPrism(Mesh, Group, MakeArrayView(Strip), StripHalfHeight);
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
    for (const auto* Field : {TEXT("RouteCount"), TEXT("RouteIndex"), TEXT("RouteState"), TEXT("CoarseStatus"),
            TEXT("CoarseRevision"), TEXT("CoarseJoinIndex")})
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
    VectorType.ContainerType = EPinContainerType::Array;
    FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("CoarsePoints"), VectorType);
    auto* Sample = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("ReadMollyRoute"),
        UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(BP, Sample, true, nullptr);
    FKismetEditorUtilities::CompileBlueprint(BP);
    return BP->Status == BS_Error ? nullptr : BP;
}

}

// Produce the owned meshes, materials, and reflected route bridge.
int32 URouteAssetAuthorCommandlet::Main(const FString&)
{
    auto* ArrowMaterial = MakeMaterial(TEXT("M_Route"), false);
    auto* ScannerMaterial = MakeMaterial(TEXT("M_RouteScanner"), true);
    auto* Strip = MakeMesh(TEXT("SM_RouteStrip"), ScannerMaterial, false);
    auto* Arrow = MakeMesh(TEXT("SM_RouteArrow"), ArrowMaterial, true);
    auto* Bridge = MakeBridge();
    return Strip && Arrow && Bridge && Save(ArrowMaterial) && Save(ScannerMaterial) &&
        Save(Strip) && Save(Arrow) && Save(Bridge) ? 0 : 1;
}

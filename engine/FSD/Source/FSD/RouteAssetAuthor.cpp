// Author the route geometry, material, and Blueprint used by the runtime.
#include "RouteAssetAuthor.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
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
// The strip uses centimeters and points along positive X.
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

// Match the scanner's BaseColor capture.
UMaterial* MakeMaterial(const TCHAR* Name)
{
    auto* Material = NewObject<UMaterial>(MakePackage(Name), Name, RF_Public | RF_Standalone);
    Material->TwoSided = true;
    auto* Color = NewObject<UMaterialExpressionConstant3Vector>(Material);
    Material->Expressions.Add(Color);
    Material->SetShadingModel(MSM_DefaultLit);
    Color->Constant = FLinearColor(0.025f, 0.85f, 1.0f);
    Material->BaseColor.Expression = Color;
    Material->PostEditChange();
    return Material;
}

// Extrude a convex polygon into a thin prism.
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

// Build the scanner's capture-only strip mesh.
UStaticMesh* MakeMesh(const TCHAR* Name, UMaterial* Material)
{
    auto* Asset = NewObject<UStaticMesh>(MakePackage(Name), Name, RF_Public | RF_Standalone);
    FMeshDescription Mesh;
    FStaticMeshAttributes Attr(Mesh);
    Attr.Register();
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    const FName Slot(TEXT("Route"));
    Attr.GetPolygonGroupMaterialSlotNames()[Group] = Slot;
    Asset->GetStaticMaterials().Add(FStaticMaterial(Material, Slot, Slot));
    const FVector2D Strip[] = {{0.f,-StripHalfWidth}, {NominalLength,-StripHalfWidth},
        {NominalLength,StripHalfWidth}, {0.f,StripHalfWidth}};
    AddPrism(Mesh, Group, MakeArrayView(Strip), StripHalfHeight);
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bBuildSimpleCollision = false;
    const TArray<const FMeshDescription*> LodMeshes{&Mesh};
    return Asset->BuildFromMeshDescriptions(LodMeshes, Params) ? Asset : nullptr;
}

UEdGraph* RouteFunction(UBlueprint* BP, FName Name);

// Test the thread in the same ProcessEvent that creates the object. Separate
// dispatcher calls can be serviced by different threads, even within one frame.
void MakeFactory(UBlueprint* BP, bool Strip)
{
    auto* Graph = RouteFunction(BP, Strip ? TEXT("TryAddRouteStrip") : TEXT("TrySpawnRouteActor"));
    TArray<UK2Node_FunctionEntry*> Entries;
    Graph->GetNodesOfClass(Entries);
    auto* Entry = Entries[0];
    FEdGraphPinType Flag;
    Flag.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    auto* Allowed = Entry->CreateUserDefinedPin(TEXT("OnGameThread"), Flag, EGPD_Output);
    FEdGraphPinType Object;
    Object.PinCategory = UEdGraphSchema_K2::PC_Object;
    Object.PinSubCategoryObject = UObject::StaticClass();
    auto* World = Strip ? nullptr : Entry->CreateUserDefinedPin(TEXT("ContextObject"), Object, EGPD_Output);
    FEdGraphPinType Class;
    Class.PinCategory = UEdGraphSchema_K2::PC_Class;
    Class.PinSubCategoryObject = Strip ? UActorComponent::StaticClass() : AActor::StaticClass();
    auto* Type = Entry->CreateUserDefinedPin(TEXT("ObjectType"), Class, EGPD_Output);
    auto* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry);
    auto* Out = Result->CreateUserDefinedPin(UEdGraphSchema_K2::PN_ReturnValue, Object, EGPD_Input);
    FGraphNodeCreator<UK2Node_IfThenElse> BranchBuilder(*Graph);
    auto* Branch = BranchBuilder.CreateNode();
    BranchBuilder.Finalize();
    Entry->FindPinChecked(UEdGraphSchema_K2::PN_Then)->BreakAllPinLinks();
    Entry->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Branch->GetExecPin());
    Allowed->MakeLinkTo(Branch->GetConditionPin());

    auto Call = [Graph](UClass* Owner, const TCHAR* Name)
    {
        FGraphNodeCreator<UK2Node_CallFunction> Builder(*Graph);
        auto* Node = Builder.CreateNode();
        Node->SetFromFunction(Owner->FindFunctionByName(Name));
        Builder.Finalize();
        return Node;
    };
    auto* Create = Strip ? Call(AActor::StaticClass(), TEXT("AddComponentByClass"))
                         : Call(UGameplayStatics::StaticClass(), TEXT("BeginDeferredActorSpawnFromClass"));
    auto* Identity = Call(UKismetMathLibrary::StaticClass(), TEXT("MakeTransform"));
    Identity->FindPinChecked(TEXT("Scale"))->DefaultValue = TEXT("1,1,1");
    Identity->GetReturnValuePin()->MakeLinkTo(Create->FindPinChecked(Strip ? TEXT("RelativeTransform") : TEXT("SpawnTransform")));
    Branch->GetThenPin()->MakeLinkTo(Create->GetExecPin());
    Type->MakeLinkTo(Create->FindPinChecked(Strip ? TEXT("Class") : TEXT("ActorClass")));
    if (Strip)
    {
        // The caller configures scanner visibility before registration.
        Create->FindPinChecked(TEXT("bManualAttachment"))->DefaultValue = TEXT("true");
        Create->FindPinChecked(TEXT("bDeferredFinish"))->DefaultValue = TEXT("true");
    }
    else
    {
        World->MakeLinkTo(Create->FindPinChecked(TEXT("WorldContextObject")));
        Create->FindPinChecked(TEXT("CollisionHandlingOverride"))->DefaultValue = TEXT("AlwaysSpawn");
        auto* Finish = Call(UGameplayStatics::StaticClass(), TEXT("FinishSpawningActor"));
        Identity->GetReturnValuePin()->MakeLinkTo(Finish->FindPinChecked(TEXT("SpawnTransform")));
        Create->GetThenPin()->MakeLinkTo(Finish->GetExecPin());
        Create->GetReturnValuePin()->MakeLinkTo(Finish->FindPinChecked(TEXT("Actor")));
        Create = Finish;
    }
    Create->GetThenPin()->MakeLinkTo(Result->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Create->GetReturnValuePin()->MakeLinkTo(Out);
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
            TEXT("CoarseRevision"), TEXT("CoarseJoinIndex"), TEXT("CaptureCoarse")})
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
    MakeFactory(BP, false);
    MakeFactory(BP, true);
    FKismetEditorUtilities::CompileBlueprint(BP);
    return BP->Status == BS_Error ? nullptr : BP;
}

// Add a simple function graph that the loader can dispatch on the game thread.
UEdGraph* RouteFunction(UBlueprint* BP, FName Name)
{
    auto* Graph = FBlueprintEditorUtils::CreateNewGraph(BP, Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UFunction>(BP, Graph, true, nullptr);
    return Graph;
}

// Replicate one complete snapshot so the solid and dashed sections share a revision.
UBlueprint* MakeRelay()
{
    const FName Name(TEXT("BP_RouteSync"));
    const FName Field(TEXT("Snapshot"));
    auto* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), MakePackage(*Name.ToString()), Name,
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    FEdGraphPinType String;
    String.PinCategory = UEdGraphSchema_K2::PC_String;
    if (!FBlueprintEditorUtils::AddMemberVariable(BP, Field, String)) return nullptr;
    BP->NewVariables.Last().PropertyFlags |= CPF_Net;
    FKismetEditorUtilities::CompileBlueprint(BP);

    auto* Write = RouteFunction(BP, TEXT("SetRouteSnapshot"));
    TArray<UK2Node_FunctionEntry*> Entries;
    Write->GetNodesOfClass(Entries);
    auto* WriteEntry = Entries[0];
    auto* Value = WriteEntry->CreateUserDefinedPin(TEXT("Payload"), String, EGPD_Output);
    FGraphNodeCreator<UK2Node_VariableSet> SetterCreator(*Write);
    auto* Setter = SetterCreator.CreateNode();
    Setter->VariableReference.SetSelfMember(Field);
    SetterCreator.Finalize();
    WriteEntry->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Setter->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Value->MakeLinkTo(Setter->FindPinChecked(Field));

    auto* Read = RouteFunction(BP, TEXT("GetRouteSnapshot"));
    Entries.Reset();
    Read->GetNodesOfClass(Entries);
    auto* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entries[0]);
    auto* Returned = Result->CreateUserDefinedPin(UEdGraphSchema_K2::PN_ReturnValue, String, EGPD_Input);
    FGraphNodeCreator<UK2Node_VariableGet> GetterCreator(*Read);
    auto* Getter = GetterCreator.CreateNode();
    Getter->VariableReference.SetSelfMember(Field);
    GetterCreator.Finalize();
    Getter->FindPinChecked(Field)->MakeLinkTo(Returned);

    FKismetEditorUtilities::CompileBlueprint(BP);
    if (BP->Status == BS_Error) return nullptr;
    auto* Defaults = CastChecked<AActor>(BP->GeneratedClass->GetDefaultObject());
    Defaults->SetReplicates(true);
    Defaults->bAlwaysRelevant = true;
    // Publish at most one snapshot per application update, with time for NetDriver scheduling.
    Defaults->NetUpdateFrequency = 5.f;
    Defaults->MinNetUpdateFrequency = 2.f;
    const auto* Snapshot = FindFProperty<FStrProperty>(BP->GeneratedClass, Field);
    return Defaults->GetIsReplicated() && Snapshot && Snapshot->HasAnyPropertyFlags(CPF_Net) ? BP : nullptr;
}

}

// Produce the scanner strip and the local and replicated route actors.
int32 URouteAssetAuthorCommandlet::Main(const FString&)
{
    auto* ScannerMaterial = MakeMaterial(TEXT("M_RouteScanner"));
    auto* Strip = MakeMesh(TEXT("SM_RouteStrip"), ScannerMaterial);
    auto* Bridge = MakeBridge();
    auto* Relay = MakeRelay();
    return Strip && Bridge && Relay && Save(ScannerMaterial) && Save(Strip) && Save(Bridge) && Save(Relay) ? 0 : 1;
}

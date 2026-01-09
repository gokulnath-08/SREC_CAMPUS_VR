#include "SRECVRLevelLoaderActor.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#include "ContentStreaming.h" // <--- CRITICAL for fixing the blur/pop-in
#include "UObject/UObjectGlobals.h"

ASRECVRLevelLoaderActor::ASRECVRLevelLoaderActor()
{
    PrimaryActorTick.bCanEverTick = false;
}

void ASRECVRLevelLoaderActor::BeginPlay()
{
    Super::BeginPlay();

    // Register for the Map Load callback
    FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(
        this,
        &ASRECVRLevelLoaderActor::OnMapLoaded
    );
}

void ASRECVRLevelLoaderActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    // Clean up delegate to prevent crashes if actor is destroyed
    FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
    Super::EndPlay(EndPlayReason);
}

void ASRECVRLevelLoaderActor::StartLoading()
{
    Progress = 0.f;
    StartAsyncLoad();
}

void ASRECVRLevelLoaderActor::StartAsyncLoad()
{
    TArray<FSoftObjectPath> AssetsToLoad;

    // 1. Prioritize the manual list (Better for Mobile/4GB RAM)
    for (const TSoftObjectPtr<UObject>& AssetPtr : HeavyAssetsToPreload)
    {
        AssetsToLoad.Add(AssetPtr.ToSoftObjectPath());
    }

    // 2. If list is empty, Fallback to scanning /Game (Dangerous on Mobile!)
    if (AssetsToLoad.Num() == 0)
    {
        // Warn the developer
        UE_LOG(LogTemp, Warning, TEXT("SRECVR: No HeavyAssets defined. Scanning entire project. This may crash on mobile."));

        FAssetRegistryModule& ARM = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
        FARFilter Filter;
        Filter.PackagePaths.Add("/Game");
        Filter.bRecursivePaths = true;

        TArray<FAssetData> Found;
        ARM.Get().GetAssets(Filter, Found);
        for (const FAssetData& Data : Found)
        {
            AssetsToLoad.Add(Data.ToSoftObjectPath());
        }
    }

    // Request Async Load
    Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
        AssetsToLoad,
        FStreamableDelegate::CreateUObject(this, &ASRECVRLevelLoaderActor::OnAssetsLoaded),
        FStreamableManager::AsyncLoadHighPriority
    );

    // Start Fake Progress Bar
    GetWorld()->GetTimerManager().SetTimer(
        ProgressTimer,
        this,
        &ASRECVRLevelLoaderActor::TickProgress,
        0.05f,
        true
    );
}

void ASRECVRLevelLoaderActor::TickProgress()
{
    if (!Handle.IsValid()) return;

    // Scale to 85%
    Progress = Handle->GetProgress() * 85.f;
    BP_OnProgress(Progress);
}

void ASRECVRLevelLoaderActor::OnAssetsLoaded()
{
    GetWorld()->GetTimerManager().ClearTimer(ProgressTimer);

    Progress = 90.f;
    BP_OnProgress(Progress);

    // Open the Level
    // CHECK: If you renamed your map file, update "SREC_CAMPUS" to your new map name here.
    UGameplayStatics::OpenLevel(this, "SREC_CAMPUS");
}

void ASRECVRLevelLoaderActor::OnMapLoaded(UWorld* LoadedWorld)
{
    // Verify this is the correct map
    // CHECK: Update map name check here as well if the .umap file was renamed.
    if (!LoadedWorld || LoadedWorld->GetName() != TEXT("SREC_CAMPUS"))
        return;

    // --- THE FIX: Force Texture Streaming ---
    // This forces the engine to load high-res textures immediately.
    // It prevents the "blurry" look when the level first opens.
    IStreamingManager& StreamingManager = IStreamingManager::Get();
    StreamingManager.StreamAllResources(10.0f); // Give it a 10s budget to load textures

    // --- THE FIX: Add a Delay for the GPU ---
    // Even after textures load, the GPU needs 1-2 frames to actually draw them.
    // We wait 1.5 seconds before removing the UI.

    if (UWorld* World = GetWorld())
    {
        FTimerHandle FinalizeTimer;
        World->GetTimerManager().SetTimer(
            FinalizeTimer,
            this,
            &ASRECVRLevelLoaderActor::FinalizeLevelAndRemoveUI,
            1.5f, // Wait 1.5 seconds
            false
        );
    }
}

void ASRECVRLevelLoaderActor::FinalizeLevelAndRemoveUI()
{
    Progress = 100.f;
    BP_OnProgress(Progress);

    // NOW it is safe to remove the Loading Screen
    BP_OnLevelReady();
}
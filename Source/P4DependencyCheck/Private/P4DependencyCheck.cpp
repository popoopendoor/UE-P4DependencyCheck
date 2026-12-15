#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Interfaces/IPluginManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "UObject/ObjectRedirector.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace P4Dependencies
{
using FJson = TSharedPtr<FJsonObject>;
using FChoice = TSharedPtr<FString>;

static FText Label(const FString& S) { return FText::FromString(S); }
static IAssetRegistry& Registry() { return FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get(); }

// -----------------------------------------------------------------------------
// Visual Style Tokens (Harmonized with UE5 Starship Dark Theme)
// -----------------------------------------------------------------------------
enum class EBadgeTone : uint8
{
    Neutral,
    Success,
    Info,
    Warning,
    Dirty,
    Redirect,
    Danger,
    Root
};

struct FStatusTag
{
    FString Text;
    EBadgeTone Tone = EBadgeTone::Neutral;
};

struct FPalette
{
    FSlateRoundedBoxBrush HeaderCard;
    FSlateRoundedBoxBrush SurfaceCard;
    FSlateRoundedBoxBrush RecessedCard;
    FSlateRoundedBoxBrush ErrorBanner;
    FSlateRoundedBoxBrush BusyBanner;
    FSlateRoundedBoxBrush FilterActive;
    FSlateRoundedBoxBrush FilterIdle;
    FSlateRoundedBoxBrush ChainStepCard;

    FSlateRoundedBoxBrush BadgeNeutral;
    FSlateRoundedBoxBrush BadgeSuccess;
    FSlateRoundedBoxBrush BadgeInfo;
    FSlateRoundedBoxBrush BadgeWarning;
    FSlateRoundedBoxBrush BadgeDirty;
    FSlateRoundedBoxBrush BadgeRedirect;
    FSlateRoundedBoxBrush BadgeDanger;
    FSlateRoundedBoxBrush BadgeRoot;

    FPalette()
        : HeaderCard(FLinearColor(0.025f, 0.028f, 0.036f, 1.0f), 6.0f, FLinearColor(0.08f, 0.09f, 0.12f, 1.0f), 1.0f)
        , SurfaceCard(FLinearColor(0.020f, 0.022f, 0.028f, 1.0f), 6.0f, FLinearColor(0.065f, 0.072f, 0.092f, 1.0f), 1.0f)
        , RecessedCard(FLinearColor(0.012f, 0.013f, 0.017f, 1.0f), 6.0f, FLinearColor(0.055f, 0.062f, 0.080f, 1.0f), 1.0f)
        , ErrorBanner(FLinearColor(0.14f, 0.025f, 0.032f, 1.0f), 5.0f, FLinearColor(0.55f, 0.12f, 0.15f, 1.0f), 1.0f)
        , BusyBanner(FLinearColor(0.018f, 0.048f, 0.082f, 1.0f), 5.0f, FLinearColor(0.09f, 0.28f, 0.50f, 1.0f), 1.0f)
        , FilterActive(FLinearColor(0.045f, 0.14f, 0.27f, 1.0f), 4.0f, FLinearColor(0.16f, 0.46f, 0.85f, 1.0f), 1.0f)
        , FilterIdle(FLinearColor(0.028f, 0.032f, 0.040f, 1.0f), 4.0f, FLinearColor(0.065f, 0.072f, 0.090f, 1.0f), 1.0f)
        , ChainStepCard(FLinearColor(0.024f, 0.027f, 0.035f, 1.0f), 4.0f, FLinearColor(0.065f, 0.072f, 0.092f, 1.0f), 1.0f)
        , BadgeNeutral(FLinearColor(0.040f, 0.044f, 0.055f, 1.0f), 3.5f, FLinearColor(0.11f, 0.12f, 0.15f, 1.0f), 1.0f)
        , BadgeSuccess(FLinearColor(0.016f, 0.085f, 0.048f, 1.0f), 3.5f, FLinearColor(0.08f, 0.34f, 0.19f, 1.0f), 1.0f)
        , BadgeInfo(FLinearColor(0.015f, 0.075f, 0.125f, 1.0f), 3.5f, FLinearColor(0.08f, 0.33f, 0.55f, 1.0f), 1.0f)
        , BadgeWarning(FLinearColor(0.125f, 0.068f, 0.012f, 1.0f), 3.5f, FLinearColor(0.50f, 0.27f, 0.04f, 1.0f), 1.0f)
        , BadgeDirty(FLinearColor(0.145f, 0.050f, 0.014f, 1.0f), 3.5f, FLinearColor(0.58f, 0.21f, 0.05f, 1.0f), 1.0f)
        , BadgeRedirect(FLinearColor(0.082f, 0.028f, 0.140f, 1.0f), 3.5f, FLinearColor(0.36f, 0.14f, 0.60f, 1.0f), 1.0f)
        , BadgeDanger(FLinearColor(0.150f, 0.024f, 0.032f, 1.0f), 3.5f, FLinearColor(0.60f, 0.11f, 0.15f, 1.0f), 1.0f)
        , BadgeRoot(FLinearColor(0.028f, 0.072f, 0.155f, 1.0f), 3.5f, FLinearColor(0.14f, 0.36f, 0.72f, 1.0f), 1.0f)
    {}

    const FSlateBrush* GetBadgeBrush(EBadgeTone Tone) const
    {
        switch (Tone)
        {
        case EBadgeTone::Success:  return &BadgeSuccess;
        case EBadgeTone::Info:     return &BadgeInfo;
        case EBadgeTone::Warning:  return &BadgeWarning;
        case EBadgeTone::Dirty:    return &BadgeDirty;
        case EBadgeTone::Redirect: return &BadgeRedirect;
        case EBadgeTone::Danger:   return &BadgeDanger;
        case EBadgeTone::Root:     return &BadgeRoot;
        default:                   return &BadgeNeutral;
        }
    }

    static FLinearColor GetBadgeTextColor(EBadgeTone Tone)
    {
        switch (Tone)
        {
        case EBadgeTone::Success:  return FLinearColor(0.28f, 0.88f, 0.52f, 1.0f);
        case EBadgeTone::Info:     return FLinearColor(0.32f, 0.78f, 1.00f, 1.0f);
        case EBadgeTone::Warning:  return FLinearColor(1.00f, 0.76f, 0.26f, 1.0f);
        case EBadgeTone::Dirty:    return FLinearColor(1.00f, 0.58f, 0.28f, 1.0f);
        case EBadgeTone::Redirect: return FLinearColor(0.80f, 0.54f, 1.00f, 1.0f);
        case EBadgeTone::Danger:   return FLinearColor(1.00f, 0.42f, 0.46f, 1.0f);
        case EBadgeTone::Root:     return FLinearColor(0.55f, 0.78f, 1.00f, 1.0f);
        default:                   return FLinearColor(0.68f, 0.72f, 0.80f, 1.0f);
        }
    }
};

static const FPalette& Palette()
{
    static const FPalette Instance;
    return Instance;
}

static TSharedRef<SWidget> MakeBadge(const FString& Text, EBadgeTone Tone, float FontSize = 8.5f, const FString& ToolTip = FString())
{
    return SNew(SBorder)
        .BorderImage(Palette().GetBadgeBrush(Tone))
        .Padding(FMargin(6.0f, 1.5f))
        .ToolTipText(ToolTip.IsEmpty() ? FText::GetEmpty() : Label(ToolTip))
        [
            SNew(STextBlock)
            .Text(Label(Text))
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", FontSize))
            .ColorAndOpacity(FPalette::GetBadgeTextColor(Tone))
        ];
}

// -----------------------------------------------------------------------------
// Data Model & Dependency Collection
// -----------------------------------------------------------------------------
struct FItem
{
    FName Package;
    FString AssetName;
    FString FolderPath;
    FString AssetClass;
    FString File;
    FString Chain;
    TArray<FName> ChainPackages;
    FString Status;
    FString BlockReason;
    TArray<FStatusTag> Tags;
    FAssetData Asset;
    FJson State;

    bool IsRoot = false;
    bool Checked = false;
    bool CanMove = false;
    bool Redirect = false;
    bool Dirty = false;
    bool HasIssue = false;
    bool HasBlockingError = false;
    int32 SeverityRank = 4;
};
using FEntry = TSharedPtr<FItem>;

enum class EFilterMode : uint8
{
    Issues,
    Movable,
    Redirectors,
    Dirty,
    All
};

static const FName ColCheck(TEXT("Check"));
static const FName ColStatus(TEXT("Status"));
static const FName ColAsset(TEXT("Asset"));
static const FName ColP4(TEXT("P4"));
static const FName ColActions(TEXT("Actions"));

static TArray<FEntry> Collect(const TArray<FName>& Roots)
{
    TArray<FEntry> Out;
    TArray<FName> Queue = Roots;
    TSet<FName> RootSet(Roots);
    TMap<FName, FString> Chains;
    TMap<FName, TArray<FName>> ChainPaths;

    for (FName Root : Roots)
    {
        Chains.Add(Root, Root.ToString());
        ChainPaths.Add(Root, TArray<FName>{ Root });
    }

    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    for (int32 Index = 0; Index < Queue.Num(); ++Index)
    {
        const FName Name = Queue[Index];
        FString Path;
        if (!FPackageName::TryConvertLongPackageNameToFilename(Name.ToString(), Path)) continue;
        Path = FPaths::ConvertRelativePathToFull(Path);
        if (!FPaths::IsUnderDirectory(Path, Project)) continue;

        FEntry Row = MakeShared<FItem>();
        Row->Package = Name;
        Row->IsRoot = RootSet.Contains(Name);
        Row->Chain = Chains.FindChecked(Name);
        Row->ChainPackages = ChainPaths.FindChecked(Name);

        const FString LongPkg = Name.ToString();
        Row->AssetName = FPackageName::GetShortName(LongPkg);
        Row->FolderPath = FPackageName::GetLongPackagePath(LongPkg);

        TArray<FAssetData> Assets;
        Registry().GetAssetsByPackageName(Name, Assets);
        if (Assets.Num())
        {
            Row->Asset = Assets[0];
        }
        for (const FAssetData& Asset : Assets)
        {
            if (Asset.IsRedirector())
            {
                Row->Asset = Asset;
                Row->Redirect = true;
                break;
            }
        }
        if (Row->Asset.IsValid())
        {
            Row->AssetClass = Row->Asset.AssetClassPath.GetAssetName().ToString();
        }

        Row->File = Path + (FPaths::FileExists(Path + TEXT(".umap")) ? TEXT(".umap") : TEXT(".uasset"));
        FPaths::MakePlatformFilename(Row->File);

        if (UPackage* Package = FindPackage(nullptr, *LongPkg))
        {
            Row->Dirty = Package->IsDirty();
        }
        Out.Add(Row);

        TArray<FName> Dependencies;
        Registry().GetDependencies(Name, Dependencies, UE::AssetRegistry::EDependencyCategory::Package);
        for (FName Dep : Dependencies)
        {
            const FString LongName = Dep.ToString();
            if (Chains.Contains(Dep) || LongName.StartsWith(TEXT("/Script/")) || LongName.StartsWith(TEXT("/Engine/"))) continue;
            Chains.Add(Dep, Row->Chain + TEXT("\n  → ") + LongName);
            TArray<FName> NextPath = Row->ChainPackages;
            NextPath.Add(Dep);
            ChainPaths.Add(Dep, MoveTemp(NextPath));
            Queue.Add(Dep);
        }
    }
    return Out;
}

static FJson Query(FJson Request, const FString& Script, const FString& Python)
{
    FString Body, Output, Error;
    FJsonSerializer::Serialize(Request.ToSharedRef(), TJsonWriterFactory<>::Create(&Body));
    const FString Temp = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("uep4"), TEXT(".json"));
    int32 Code = -1;
    if (FFileHelper::SaveStringToFile(Body, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        const FString Args = FString::Printf(TEXT("-I -B \"%s\" \"%s\""), *Script, *Temp);
        FPlatformProcess::ExecProcess(*Python, *Args, &Code, &Output, &Error);
        IFileManager::Get().Delete(*Temp);
    }
    FJson Result;
    if (Code || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Output), Result) || !Result)
    {
        Result = MakeShared<FJsonObject>();
        Result->SetStringField(TEXT("error"), TEXT("无法执行 UE Python / P4 查询\n") + Error);
    }
    return Result;
}

// -----------------------------------------------------------------------------
// Forward Declaration & Multi-Column Table Row
// -----------------------------------------------------------------------------
class SCheck;

class SDependencyRow : public SMultiColumnTableRow<FEntry>
{
public:
    SLATE_BEGIN_ARGS(SDependencyRow) {}
        SLATE_ARGUMENT(FEntry, Item)
        SLATE_ARGUMENT(TWeakPtr<SCheck>, OwnerPanel)
    SLATE_END_ARGS()

    void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable);
    virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

private:
    FEntry Item;
    TWeakPtr<SCheck> OwnerPanel;
};

// -----------------------------------------------------------------------------
// Main Panel Widget
// -----------------------------------------------------------------------------
class SCheck : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SCheck) {} SLATE_END_ARGS()

    void Construct(const FArguments&, TArray<FName> InRoots)
    {
        Roots = MoveTemp(InRoots);

        ChildSlot
        [
            SNew(SBorder)
            .BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
            .Padding(12.0f)
            [
                SNew(SVerticalBox)

                // 1. Header Banner (Workspace + Live Stats)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                [
                    BuildHeaderBanner()
                ]

                // 2. Inline Busy Indicator (visible only while Busy)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                [
                    SNew(SBorder)
                    .BorderImage(&Palette().BusyBanner)
                    .Padding(FMargin(12.0f, 7.0f))
                    .Visibility_Lambda([this] { return Busy ? EVisibility::Visible : EVisibility::Collapsed; })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
                        [
                            SNew(SCircularThrobber).Radius(8.0f)
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] { return Label(BusyMessage); })
                            .ColorAndOpacity(FLinearColor(0.55f, 0.84f, 1.0f, 1.0f))
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
                        ]
                    ]
                ]

                // 3. Inline Error Banner (visible only when LastError is non-empty)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                [
                    SNew(SBorder)
                    .BorderImage(&Palette().ErrorBanner)
                    .Padding(FMargin(12.0f, 7.0f))
                    .Visibility_Lambda([this] { return LastError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                        [
                            SNew(SImage)
                            .Image(FAppStyle::GetBrush("Icons.ErrorWithColor"))
                            .DesiredSizeOverride(FVector2D(16.0f, 16.0f))
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] { return Label(LastError); })
                            .ColorAndOpacity(FLinearColor(1.0f, 0.62f, 0.65f, 1.0f))
                            .AutoWrapText(true)
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                            .ToolTipText(Label(TEXT("关闭错误提示")))
                            .OnClicked_Lambda([this] { LastError.Reset(); return FReply::Handled(); })
                            [
                                SNew(SImage)
                                .Image(FAppStyle::GetBrush("Icons.X"))
                                .ColorAndOpacity(FSlateColor::UseForeground())
                            ]
                        ]
                    ]
                ]

                // 4. Target Changelist & Create Changelist Card
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                [
                    SNew(SBox)
                    .IsEnabled_Lambda([this] { return !Busy; })
                    [
                        BuildChangelistCard()
                    ]
                ]

                // 5. Filter Tabs, Search Box, and Batch Selection Bar
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
                [
                    SNew(SBox)
                    .IsEnabled_Lambda([this] { return !Busy; })
                    [
                        BuildFilterAndSelectionBar()
                    ]
                ]

                // 6. Main Resizable Splitter: Dependency List + Interactive Reference Chain Detail
                + SVerticalBox::Slot().FillHeight(1.0f)
                [
                    SNew(SSplitter)
                    .Orientation(Orient_Vertical)
                    .PhysicalSplitterHandleSize(6.0f)
                    + SSplitter::Slot().Value(0.72f).MinSize(180.0f)
                    [
                        BuildListCard()
                    ]
                    + SSplitter::Slot().Value(0.28f).MinSize(110.0f)
                    [
                        BuildDetailCard()
                    ]
                ]

                // 7. Footer Action Bar
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
                [
                    BuildFooterBar()
                ]
            ]
        ];

        UpdateDetailPanel();
        Refresh();
    }

    // -------------------------------------------------------------------------
    // Public Helpers Called by Row Widgets
    // -------------------------------------------------------------------------
    void SyncAssetToBrowser(const FEntry& Row) const
    {
        if (!Row) return;
        FAssetData TargetAsset = Row->Asset;
        if (!TargetAsset.IsValid())
        {
            TArray<FAssetData> Found;
            Registry().GetAssetsByPackageName(Row->Package, Found);
            if (Found.Num() > 0) TargetAsset = Found[0];
        }
        if (TargetAsset.IsValid())
        {
            FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToAssets(TArray<FAssetData>{ TargetAsset });
        }
    }

    void OpenAssetEditor(const FEntry& Row) const
    {
        if (!Row || !Row->Asset.IsValid() || Row->Redirect || !GEditor) return;
        if (UObject* Obj = Row->Asset.GetAsset())
        {
            if (UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
            {
                AssetEditors->OpenEditorForAsset(Obj);
            }
        }
    }

    void SaveSinglePackage(const FEntry& Row)
    {
        if (!Row || !Row->Dirty) return;
        if (UPackage* Pkg = FindPackage(nullptr, *Row->Package.ToString()))
        {
            TArray<UPackage*> ToSave{ Pkg };
            FEditorFileUtils::PromptForCheckoutAndSave(ToSave, /*bCheckDirty=*/true, /*bPromptToSave=*/true);
            Refresh();
        }
    }

    FString GetTargetCL() const { return Target; }

    void JumpToPackage(FName PackageName)
    {
        // Try finding in currently visible items first
        for (const FEntry& Row : Visible)
        {
            if (Row->Package == PackageName)
            {
                List->SetSelection(Row, ESelectInfo::Direct);
                List->RequestScrollIntoView(Row);
                SelectedItem = Row;
                UpdateDetailPanel();
                return;
            }
        }
        // If hidden by current filter, switch to All and select it
        for (const FEntry& Row : Items)
        {
            if (Row->Package == PackageName)
            {
                ActiveFilter = EFilterMode::All;
                SearchQuery.Reset();
                if (SearchBox) SearchBox->SetText(FText::GetEmpty());
                Filter();
                List->SetSelection(Row, ESelectInfo::Direct);
                List->RequestScrollIntoView(Row);
                SelectedItem = Row;
                UpdateDetailPanel();
                return;
            }
        }
        // Fallback: locate directly in Content Browser
        TArray<FAssetData> Found;
        Registry().GetAssetsByPackageName(PackageName, Found);
        if (Found.Num() > 0)
        {
            FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToAssets(TArray<FAssetData>{ Found[0] });
        }
    }

private:
    // -------------------------------------------------------------------------
    // State
    // -------------------------------------------------------------------------
    TArray<FName> Roots;
    TArray<FEntry> Items;
    TArray<FEntry> Visible;
    TArray<FChoice> Choices;
    FEntry SelectedItem;

    TSharedPtr<SListView<FEntry>> List;
    TSharedPtr<SComboBox<FChoice>> Combo;
    TSharedPtr<SEditableTextBox> Description;
    TSharedPtr<SSearchBox> SearchBox;
    TSharedPtr<SBox> DetailContainer;

    FJson Changes;
    FString Workspace;
    FString Target;
    FString BusyMessage;
    FString LastError;
    FString SearchQuery;

    bool Busy = false;
    EFilterMode ActiveFilter = EFilterMode::Issues;
    FName SortColumn = ColStatus;
    EColumnSortMode::Type SortMode = EColumnSortMode::Ascending;

    // Cached summary counts updated inside Filter()
    int32 IssueCount = 0;
    int32 MovableCount = 0;
    int32 RedirectCount = 0;
    int32 DirtyCount = 0;

    // -------------------------------------------------------------------------
    // Dynamic Counts for Live UI Feedback
    // -------------------------------------------------------------------------
    int32 CountCheckedMovable() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items)
        {
            if (Row->Checked && Row->CanMove) ++Count;
        }
        return Count;
    }

    int32 CountCheckedRedirectors() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items)
        {
            if (Row->Checked && Row->Redirect) ++Count;
        }
        return Count;
    }

    int32 CountTotalChecked() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items)
        {
            if (Row->Checked) ++Count;
        }
        return Count;
    }

    int32 CountVisibleMovable() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Visible)
        {
            if (Row->CanMove) ++Count;
        }
        return Count;
    }

    int32 CountVisibleRedirectors() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Visible)
        {
            if (Row->Redirect) ++Count;
        }
        return Count;
    }

    ECheckBoxState GetHeaderCheckState() const
    {
        int32 Selectable = 0;
        int32 Checked = 0;
        for (const FEntry& Row : Visible)
        {
            if (Row->CanMove || Row->Redirect)
            {
                ++Selectable;
                if (Row->Checked) ++Checked;
            }
        }
        if (Selectable == 0 || Checked == 0) return ECheckBoxState::Unchecked;
        if (Checked == Selectable) return ECheckBoxState::Checked;
        return ECheckBoxState::Undetermined;
    }

    void OnHeaderCheckChanged(ECheckBoxState NewState)
    {
        const bool bCheck = (NewState == ECheckBoxState::Checked);
        for (FEntry& Row : Visible)
        {
            if (Row->CanMove || Row->Redirect)
            {
                Row->Checked = bCheck;
            }
        }
    }

    // -------------------------------------------------------------------------
    // Formatting Helpers
    // -------------------------------------------------------------------------
    FString GetChangeDescription(const FString& Id) const
    {
        if (!Changes.IsValid() || Id.IsEmpty() || !Changes->HasField(Id)) return FString();
        return Changes->GetStringField(Id);
    }

    FString ChoiceLabel(const FString& Id, int32 MaxDescLen = 52) const
    {
        if (Id.IsEmpty()) return TEXT("请选择目标变更单...");
        FString Desc = GetChangeDescription(Id);
        if (Desc.Len() > MaxDescLen)
        {
            Desc = Desc.Left(MaxDescLen) + TEXT("…");
        }
        return Desc.IsEmpty() ? (TEXT("#") + Id) : FString::Printf(TEXT("#%s   %s"), *Id, *Desc);
    }

    // -------------------------------------------------------------------------
    // UI Builders
    // -------------------------------------------------------------------------
    TSharedRef<SWidget> MakeStatPill(
        const FString& Caption,
        TAttribute<FText> ValueText,
        EBadgeTone Tone,
        TAttribute<EVisibility> VisibilityAttr = EVisibility::Visible,
        FOnClicked OnClick = FOnClicked())
    {
        TSharedRef<SWidget> Content = SNew(SBorder)
            .BorderImage(Palette().GetBadgeBrush(Tone))
            .Padding(FMargin(9.0f, 4.0f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(Caption))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    .ColorAndOpacity(FLinearColor(0.76f, 0.80f, 0.86f, 0.92f))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(ValueText)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.5f))
                    .ColorAndOpacity(FPalette::GetBadgeTextColor(Tone))
                ]
            ];

        if (OnClick.IsBound())
        {
            return SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "InvisibleButton")
                .ContentPadding(0.0f)
                .Visibility(VisibilityAttr)
                .ToolTipText(Label(TEXT("点击筛选：") + Caption))
                .OnClicked(OnClick)
                [
                    Content
                ];
        }

        return SNew(SBox)
            .Visibility(VisibilityAttr)
            [
                Content
            ];
    }

    TSharedRef<SWidget> BuildHeaderBanner()
    {
        return SNew(SBorder)
            .BorderImage(&Palette().HeaderCard)
            .Padding(FMargin(14.0f, 10.0f))
            [
                SNew(SHorizontalBox)
                // Left: Icon + Title + Workspace
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("SourceControl.Changelist"))
                        .DesiredSizeOverride(FVector2D(22.0f, 22.0f))
                        .ColorAndOpacity(FLinearColor(0.35f, 0.72f, 1.0f, 1.0f))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                            [
                                SNew(STextBlock)
                                .Text(Label(TEXT("P4 依赖检查")))
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 11.5f))
                                .ColorAndOpacity(FLinearColor(0.95f, 0.96f, 0.98f, 1.0f))
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [
                                SNew(SBorder)
                                .BorderImage(Palette().GetBadgeBrush(EBadgeTone::Neutral))
                                .Padding(FMargin(7.0f, 1.5f))
                                [
                                    SNew(STextBlock)
                                    .Text_Lambda([this] { return Label(Workspace.IsEmpty() ? TEXT("连接 P4 中...") : Workspace); })
                                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 8.5f))
                                    .ColorAndOpacity(FLinearColor(0.75f, 0.82f, 0.92f, 1.0f))
                                ]
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text(Label(TEXT("基于已保存的项目资源递归分析引用 · 双击定位资源 · 右键更多操作")))
                            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                            .ColorAndOpacity(FLinearColor(0.54f, 0.58f, 0.66f, 1.0f))
                        ]
                    ]
                ]

                // Right: Live Clickable Stat Pills
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("选中"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(Roots.Num()); }), EBadgeTone::Root)
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("总计"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(Items.Num()); }), EBadgeTone::Neutral,
                            EVisibility::Visible, FOnClicked::CreateLambda([this] { SetFilter(EFilterMode::All); return FReply::Handled(); }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("需关注"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(IssueCount); }),
                            EBadgeTone::Warning, EVisibility::Visible,
                            FOnClicked::CreateLambda([this] { SetFilter(EFilterMode::Issues); return FReply::Handled(); }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("可移入"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(MovableCount); }),
                            EBadgeTone::Info, EVisibility::Visible,
                            FOnClicked::CreateLambda([this] { SetFilter(EFilterMode::Movable); return FReply::Handled(); }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("重定向器"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(RedirectCount); }),
                            EBadgeTone::Redirect,
                            TAttribute<EVisibility>::CreateLambda([this] { return RedirectCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; }),
                            FOnClicked::CreateLambda([this] { SetFilter(EFilterMode::Redirectors); return FReply::Handled(); }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(3.0f, 0.0f)
                    [
                        MakeStatPill(TEXT("未保存"), TAttribute<FText>::CreateLambda([this] { return FText::AsNumber(DirtyCount); }),
                            EBadgeTone::Dirty,
                            TAttribute<EVisibility>::CreateLambda([this] { return DirtyCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; }),
                            FOnClicked::CreateLambda([this] { SetFilter(EFilterMode::Dirty); return FReply::Handled(); }))
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildChangelistCard()
    {
        return SNew(SBorder)
            .BorderImage(&Palette().SurfaceCard)
            .Padding(FMargin(12.0f, 9.0f))
            [
                SNew(SHorizontalBox)
                // Target CL label + ComboBox
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("目标变更单")))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                    .ColorAndOpacity(FLinearColor(0.84f, 0.87f, 0.92f, 1.0f))
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SAssignNew(Combo, SComboBox<FChoice>)
                    .OptionsSource(&Choices)
                    .ToolTipText_Lambda([this] {
                        return Target.IsEmpty()
                            ? Label(TEXT("选择要将依赖文件添加或移入的 P4 待提交变更单"))
                            : Label(TEXT("#") + Target + TEXT("\n") + GetChangeDescription(Target));
                    })
                    .OnGenerateWidget_Lambda([this](FChoice V) -> TSharedRef<SWidget> {
                        const FString Id = V.IsValid() ? *V : FString();
                        const FString FullDesc = GetChangeDescription(Id);
                        return SNew(SBox)
                            .Padding(FMargin(6.0f, 4.0f))
                            .ToolTipText(Label(TEXT("#") + Id + (FullDesc.IsEmpty() ? FString() : TEXT("\n") + FullDesc)))
                            [
                                SNew(SHorizontalBox)
                                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                                [
                                    MakeBadge(TEXT("#") + Id, EBadgeTone::Info, 8.5f)
                                ]
                                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                                [
                                    SNew(STextBlock)
                                    .Text(Label(FullDesc.IsEmpty() ? TEXT("(无描述)") : FullDesc))
                                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                                ]
                            ];
                    })
                    .OnSelectionChanged_Lambda([this](FChoice V, ESelectInfo::Type) {
                        if (V.IsValid())
                        {
                            Target = *V;
                            Filter();
                        }
                    })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] { return Target.IsEmpty() ? FText::GetEmpty() : Label(TEXT("#") + Target); })
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                            .ColorAndOpacity(FLinearColor(0.38f, 0.78f, 1.0f, 1.0f))
                            .Visibility_Lambda([this] { return Target.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] {
                                if (Target.IsEmpty()) return Label(TEXT("请选择目标变更单..."));
                                FString Desc = GetChangeDescription(Target);
                                return Label(Desc.IsEmpty() ? TEXT("(无描述)") : Desc);
                            })
                            .ColorAndOpacity_Lambda([this] {
                                return Target.IsEmpty()
                                    ? FSlateColor(FLinearColor(0.55f, 0.58f, 0.65f, 1.0f))
                                    : FSlateColor(FLinearColor(0.90f, 0.92f, 0.96f, 1.0f));
                            })
                            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                        ]
                    ]
                ]

                // Divider
                + SHorizontalBox::Slot().AutoWidth().Padding(14.0f, 2.0f)
                [
                    SNew(SSeparator).Orientation(Orient_Vertical).Thickness(1.0f)
                ]

                // Create New Changelist
                + SHorizontalBox::Slot().FillWidth(0.68f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                [
                    SAssignNew(Description, SEditableTextBox)
                    .HintText(Label(TEXT("输入单行描述以新建变更单（回车创建）...")))
                    .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitType) {
                        if (CommitType == ETextCommit::OnEnter)
                        {
                            CreateChangelist();
                        }
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(10.0f, 4.0f))
                    .IsEnabled_Lambda([this] {
                        return !Busy && Description.IsValid() && !Description->GetText().ToString().TrimStartAndEnd().IsEmpty();
                    })
                    .ToolTipText(Label(TEXT("在当前 P4 工作区创建一个新的空变更单并自动选中")))
                    .OnClicked(this, &SCheck::CreateChangelist)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                        [
                            SNew(SImage)
                            .Image(FAppStyle::GetBrush("Icons.Plus"))
                            .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                            .ColorAndOpacity(FSlateColor::UseForeground())
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(STextBlock).Text(Label(TEXT("新建变更单")))
                        ]
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> MakeFilterTab(
        EFilterMode Mode,
        const FString& Title,
        TFunction<int32()> CountGetter,
        TAttribute<EVisibility> VisibilityAttr = EVisibility::Visible)
    {
        return SNew(SButton)
            .ButtonStyle(FAppStyle::Get(), "InvisibleButton")
            .ContentPadding(0.0f)
            .Visibility(VisibilityAttr)
            .OnClicked_Lambda([this, Mode] {
                SetFilter(Mode);
                return FReply::Handled();
            })
            [
                SNew(SBorder)
                .BorderImage_Lambda([this, Mode]() -> const FSlateBrush* {
                    return ActiveFilter == Mode ? &Palette().FilterActive : &Palette().FilterIdle;
                })
                .Padding(FMargin(10.0f, 5.0f))
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .Text_Lambda([Title, CountGetter] {
                            return Label(FString::Printf(TEXT("%s (%d)"), *Title, CountGetter()));
                        })
                        .Font_Lambda([this, Mode] {
                            return FCoreStyle::GetDefaultFontStyle(ActiveFilter == Mode ? "Bold" : "Regular", 8.8f);
                        })
                        .ColorAndOpacity_Lambda([this, Mode] {
                            return ActiveFilter == Mode
                                ? FSlateColor(FLinearColor(0.88f, 0.95f, 1.0f, 1.0f))
                                : FSlateColor(FLinearColor(0.70f, 0.74f, 0.80f, 1.0f));
                        })
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildFilterAndSelectionBar()
    {
        return SNew(SHorizontalBox)
            // Segmented Filter Pills
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
                [
                    MakeFilterTab(EFilterMode::Issues, TEXT("需关注"), [this] { return IssueCount; })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
                [
                    MakeFilterTab(EFilterMode::Movable, TEXT("可移入"), [this] { return MovableCount; })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
                [
                    MakeFilterTab(EFilterMode::Redirectors, TEXT("重定向器"), [this] { return RedirectCount; },
                        TAttribute<EVisibility>::CreateLambda([this] {
                            return (RedirectCount > 0 || ActiveFilter == EFilterMode::Redirectors) ? EVisibility::Visible : EVisibility::Collapsed;
                        }))
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
                [
                    MakeFilterTab(EFilterMode::Dirty, TEXT("未保存"), [this] { return DirtyCount; },
                        TAttribute<EVisibility>::CreateLambda([this] {
                            return (DirtyCount > 0 || ActiveFilter == EFilterMode::Dirty) ? EVisibility::Visible : EVisibility::Collapsed;
                        }))
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
                [
                    MakeFilterTab(EFilterMode::All, TEXT("全部"), [this] { return Items.Num(); })
                ]
            ]

            // Real-time Search Box
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
            [
                SAssignNew(SearchBox, SSearchBox)
                .HintText(Label(TEXT("搜索资源名、路径、类型、状态或变更单...")))
                .OnTextChanged_Lambda([this](const FText& NewText) {
                    SearchQuery = NewText.ToString().TrimStartAndEnd();
                    Filter();
                })
            ]

            // Quick Batch Selection Buttons
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 5.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(8.0f, 4.0f))
                    .IsEnabled_Lambda([this] { return CountVisibleMovable() > 0; })
                    .ToolTipText(Label(TEXT("勾选当前列表中所有可添加或移入的文件")))
                    .OnClicked_Lambda([this] {
                        for (FEntry& Row : Visible)
                        {
                            if (Row->CanMove) Row->Checked = true;
                        }
                        return FReply::Handled();
                    })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                        [
                            SNew(SImage)
                            .Image(FAppStyle::GetBrush("Icons.Check"))
                            .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                            .ColorAndOpacity(FLinearColor(0.35f, 0.80f, 1.0f, 1.0f))
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(STextBlock).Text(Label(TEXT("全选可移入")))
                        ]
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 5.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(8.0f, 4.0f))
                    .Visibility_Lambda([this] { return RedirectCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                    .IsEnabled_Lambda([this] { return CountVisibleRedirectors() > 0; })
                    .ToolTipText(Label(TEXT("勾选当前列表中所有重定向器")))
                    .OnClicked_Lambda([this] {
                        for (FEntry& Row : Visible)
                        {
                            if (Row->Redirect) Row->Checked = true;
                        }
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock).Text(Label(TEXT("全选重定向器")))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(8.0f, 4.0f))
                    .IsEnabled_Lambda([this] { return CountTotalChecked() > 0; })
                    .ToolTipText(Label(TEXT("取消所有勾选")))
                    .OnClicked_Lambda([this] {
                        for (FEntry& Row : Items) Row->Checked = false;
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock).Text(Label(TEXT("清空勾选")))
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildListCard()
    {
        return SNew(SBorder)
            .BorderImage(&Palette().RecessedCard)
            .Padding(1.0f)
            [
                SNew(SOverlay)

                // ListView with Sortable Multi-Column Header
                + SOverlay::Slot()
                [
                    SAssignNew(List, SListView<FEntry>)
                    .ListItemsSource(&Visible)
                    .SelectionMode(ESelectionMode::Single)
                    .OnGenerateRow(this, &SCheck::MakeRow)
                    .OnContextMenuOpening(this, &SCheck::BuildContextMenu)
                    .OnSelectionChanged_Lambda([this](FEntry V, ESelectInfo::Type) {
                        SelectedItem = V;
                        UpdateDetailPanel();
                    })
                    .OnMouseButtonDoubleClick_Lambda([this](FEntry V) {
                        SyncAssetToBrowser(V);
                    })
                    .HeaderRow(
                        SNew(SHeaderRow)
                        + SHeaderRow::Column(ColCheck)
                        .FixedWidth(38.0f)
                        .HAlignHeader(HAlign_Center)
                        .VAlignHeader(VAlign_Center)
                        [
                            SNew(SCheckBox)
                            .ToolTipText(Label(TEXT("全选 / 取消全选当前列表中的可操作项")))
                            .IsChecked_Lambda([this] { return GetHeaderCheckState(); })
                            .OnCheckStateChanged(this, &SCheck::OnHeaderCheckChanged)
                        ]
                        + SHeaderRow::Column(ColStatus)
                        .DefaultLabel(Label(TEXT("状态")))
                        .FillWidth(0.28f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColStatus)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColAsset)
                        .DefaultLabel(Label(TEXT("资源（双击定位）")))
                        .FillWidth(0.49f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColAsset)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColP4)
                        .DefaultLabel(Label(TEXT("P4 状态 / 变更单")))
                        .FillWidth(0.17f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColP4)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColActions)
                        .DefaultLabel(Label(TEXT("操作")))
                        .FixedWidth(78.0f)
                        .HAlignHeader(HAlign_Center)
                    )
                ]

                // Friendly Empty State Overlay
                + SOverlay::Slot()
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                [
                    SNew(SVerticalBox)
                    .Visibility_Lambda([this] {
                        return (!Busy && Visible.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [
                        SNew(SImage)
                        .Image_Lambda([this]() -> const FSlateBrush* {
                            if (Items.Num() > 0 && IssueCount == 0 && ActiveFilter == EFilterMode::Issues && SearchQuery.IsEmpty())
                            {
                                return FAppStyle::GetBrush("SourceControl.StatusIcon.On");
                            }
                            return FAppStyle::GetBrush("Icons.Info");
                        })
                        .DesiredSizeOverride(FVector2D(28.0f, 28.0f))
                        .ColorAndOpacity_Lambda([this] {
                            if (Items.Num() > 0 && IssueCount == 0 && ActiveFilter == EFilterMode::Issues && SearchQuery.IsEmpty())
                            {
                                return FSlateColor(FLinearColor(0.28f, 0.88f, 0.52f, 1.0f));
                            }
                            return FSlateColor(FLinearColor(0.55f, 0.60f, 0.70f, 1.0f));
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 8.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 10.0f))
                        .ColorAndOpacity(FLinearColor(0.78f, 0.82f, 0.88f, 1.0f))
                        .Text_Lambda([this] {
                            if (Items.IsEmpty()) return Label(TEXT("未找到可检查的项目资源"));
                            if (IssueCount == 0 && ActiveFilter == EFilterMode::Issues && SearchQuery.IsEmpty())
                            {
                                return Label(FString::Printf(TEXT("所有 %d 个依赖资源状态正常，无需额外处理"), Items.Num()));
                            }
                            return Label(TEXT("当前筛选或搜索条件下没有匹配项"));
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                    [
                        SNew(SButton)
                        .ButtonStyle(FAppStyle::Get(), "Button")
                        .Visibility_Lambda([this] { return Items.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                        .OnClicked_Lambda([this] {
                            ActiveFilter = EFilterMode::All;
                            SearchQuery.Reset();
                            if (SearchBox) SearchBox->SetText(FText::GetEmpty());
                            Filter();
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock).Text(Label(TEXT("查看全部资源")))
                        ]
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildDetailCard()
    {
        return SNew(SBorder)
            .BorderImage(&Palette().SurfaceCard)
            .Padding(FMargin(12.0f, 8.0f))
            [
                SAssignNew(DetailContainer, SBox)
            ];
    }

    void UpdateDetailPanel()
    {
        if (!DetailContainer.IsValid()) return;

        if (!SelectedItem.IsValid())
        {
            DetailContainer->SetContent(
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("引用链与详情")))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.5f))
                    .ColorAndOpacity(FLinearColor(0.84f, 0.87f, 0.92f, 1.0f))
                ]
                + SVerticalBox::Slot().FillHeight(1.0f).VAlign(VAlign_Center).HAlign(HAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("单击列表中的任意资源查看完整引用链与详情 · 双击定位到内容浏览器 · 右键打开快捷菜单")))
                    .ColorAndOpacity(FLinearColor(0.52f, 0.56f, 0.64f, 1.0f))
                ]
            );
            return;
        }

        FEntry Row = SelectedItem;
        TSharedRef<SVerticalBox> ChainBox = SNew(SVerticalBox);

        for (int32 i = 0; i < Row->ChainPackages.Num(); ++i)
        {
            const FName StepPkg = Row->ChainPackages[i];
            const FString StepPkgStr = StepPkg.ToString();
            const FString StepName = FPackageName::GetShortName(StepPkgStr);
            const FString StepFolder = FPackageName::GetLongPackagePath(StepPkgStr);
            const bool bIsLast = (i == Row->ChainPackages.Num() - 1);
            const float LeftIndent = FMath::Min(i * 18.0f, 144.0f);

            ChainBox->AddSlot()
            .AutoHeight()
            .Padding(LeftIndent, 2.0f, 0.0f, 2.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "InvisibleButton")
                .ContentPadding(0.0f)
                .ToolTipText(Label(TEXT("点击跳转到 ") + StepPkgStr))
                .OnClicked_Lambda([this, StepPkg] {
                    JumpToPackage(StepPkg);
                    return FReply::Handled();
                })
                [
                    SNew(SBorder)
                    .BorderImage(&Palette().ChainStepCard)
                    .Padding(FMargin(8.0f, 3.5f))
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text(Label(i == 0 ? TEXT("●") : TEXT("↳")))
                            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                            .ColorAndOpacity(bIsLast ? FLinearColor(0.35f, 0.78f, 1.0f, 1.0f) : FLinearColor(0.50f, 0.55f, 0.65f, 1.0f))
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                        [
                            MakeBadge(
                                i == 0 ? TEXT("起点") : FString::Printf(TEXT("#%d"), i + 1),
                                i == 0 ? EBadgeTone::Root : (bIsLast ? EBadgeTone::Info : EBadgeTone::Neutral),
                                8.0f)
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                        [
                            SNew(STextBlock)
                            .Text(Label(StepName))
                            .Font(FCoreStyle::GetDefaultFontStyle(bIsLast ? "Bold" : "Regular", 9.0f))
                            .ColorAndOpacity(bIsLast ? FLinearColor(0.95f, 0.97f, 1.0f, 1.0f) : FLinearColor(0.82f, 0.85f, 0.90f, 1.0f))
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text(Label(StepFolder))
                            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                            .ColorAndOpacity(FLinearColor(0.48f, 0.52f, 0.60f, 1.0f))
                            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                        ]
                    ]
                ]
            ];
        }

        DetailContainer->SetContent(
            SNew(SVerticalBox)
            // Detail Header Bar
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("引用链与详情")))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.5f))
                    .ColorAndOpacity(FLinearColor(0.84f, 0.87f, 0.92f, 1.0f))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                [
                    MakeBadge(FString::Printf(TEXT("共 %d 级引用"), Row->ChainPackages.Num()), EBadgeTone::Neutral, 8.0f)
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(4.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(Row->BlockReason.IsEmpty() ? Row->File : (TEXT("说明：") + Row->BlockReason)))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    .ColorAndOpacity(Row->BlockReason.IsEmpty()
                        ? FLinearColor(0.52f, 0.56f, 0.64f, 1.0f)
                        : FLinearColor(1.0f, 0.72f, 0.34f, 1.0f))
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    .ToolTipText(Label(Row->File + (Row->BlockReason.IsEmpty() ? FString() : TEXT("\n") + Row->BlockReason)))
                ]
                // Quick Detail Action Buttons
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(7.0f, 2.5f))
                    .Visibility(Row->Dirty ? EVisibility::Visible : EVisibility::Collapsed)
                    .OnClicked_Lambda([this, Row] { SaveSinglePackage(Row); return FReply::Handled(); })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                        [
                            SNew(SImage).Image(FAppStyle::GetBrush("Icons.Save")).DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [
                            SNew(STextBlock).Text(Label(TEXT("保存"))).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                        ]
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(7.0f, 2.5f))
                    .OnClicked_Lambda([this, Row] { SyncAssetToBrowser(Row); return FReply::Handled(); })
                    [
                        SNew(STextBlock).Text(Label(TEXT("定位资源"))).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(7.0f, 2.5f))
                    .OnClicked_Lambda([Row] {
                        FPlatformApplicationMisc::ClipboardCopy(*Row->Package.ToString());
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock).Text(Label(TEXT("复制路径"))).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.0f, 0.0f)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "Button")
                    .ContentPadding(FMargin(7.0f, 2.5f))
                    .OnClicked_Lambda([Row] {
                        FPlatformApplicationMisc::ClipboardCopy(*Row->Chain);
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock).Text(Label(TEXT("复制引用链"))).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    ]
                ]
            ]

            // Scrollable Interactive Reference Chain
            + SVerticalBox::Slot().FillHeight(1.0f)
            [
                SNew(SScrollBox)
                + SScrollBox::Slot()
                [
                    ChainBox
                ]
            ]
        );
    }

    TSharedRef<SWidget> BuildFooterBar()
    {
        return SNew(SHorizontalBox)
            .IsEnabled_Lambda([this] { return !Busy; })

            // Refresh Button
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(11.0f, 5.5f))
                .OnClicked(this, &SCheck::Refresh)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("Icons.Refresh"))
                        .DesiredSizeOverride(FVector2D(13.0f, 13.0f))
                        .ColorAndOpacity(FSlateColor::UseForeground())
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Text(Label(TEXT("重新检查")))
                    ]
                ]
            ]

            // Batch Save Dirty Assets Button (only visible when DirtyCount > 0)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(11.0f, 5.5f))
                .Visibility_Lambda([this] { return DirtyCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                .ToolTipText(Label(TEXT("调用 UE 保存对话框保存依赖链中的所有未保存资源，并在完成后自动刷新")))
                .OnClicked(this, &SCheck::SaveAllDirty)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("Icons.Save"))
                        .DesiredSizeOverride(FVector2D(13.0f, 13.0f))
                        .ColorAndOpacity(FLinearColor(1.0f, 0.65f, 0.30f, 1.0f))
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Text_Lambda([this] {
                            return Label(FString::Printf(TEXT("保存未保存资源 (%d)"), DirtyCount));
                        })
                    ]
                ]
            ]

            // Live Selection Summary / Guidance
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8.0f, 0.0f)
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9.0f))
                .Text_Lambda([this] {
                    const int32 MoveCnt = CountCheckedMovable();
                    const int32 RedirCnt = CountCheckedRedirectors();
                    if (MoveCnt == 0 && RedirCnt == 0)
                    {
                        return Label(TEXT("勾选需要处理的依赖项，或使用上方「全选可移入」快速批量勾选"));
                    }
                    if (MoveCnt > 0 && Target.IsEmpty())
                    {
                        return Label(FString::Printf(TEXT("已勾选 %d 个可移入项 — 请先在上方选择或新建目标变更单"), MoveCnt));
                    }
                    TArray<FString> Parts;
                    if (MoveCnt > 0) Parts.Add(FString::Printf(TEXT("%d 个可移入"), MoveCnt));
                    if (RedirCnt > 0) Parts.Add(FString::Printf(TEXT("%d 个重定向器"), RedirCnt));
                    return Label(TEXT("已勾选：") + FString::Join(Parts, TEXT(" · ")));
                })
                .ColorAndOpacity_Lambda([this] {
                    const int32 MoveCnt = CountCheckedMovable();
                    if (MoveCnt > 0 && Target.IsEmpty())
                    {
                        return FSlateColor(FLinearColor(1.0f, 0.74f, 0.28f, 1.0f));
                    }
                    if (MoveCnt > 0 || CountCheckedRedirectors() > 0)
                    {
                        return FSlateColor(FLinearColor(0.75f, 0.88f, 1.0f, 1.0f));
                    }
                    return FSlateColor(FLinearColor(0.55f, 0.59f, 0.67f, 1.0f));
                })
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            ]

            // Fix Redirectors Button
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(12.0f, 5.5f))
                .IsEnabled_Lambda([this] { return CountCheckedRedirectors() > 0; })
                .ToolTipText_Lambda([this] {
                    return CountCheckedRedirectors() > 0
                        ? Label(TEXT("预览受影响引用方并调用 UE 修复勾选的重定向器"))
                        : Label(TEXT("请先勾选需要修复的重定向器"));
                })
                .OnClicked(this, &SCheck::Fix)
                [
                    SNew(STextBlock).Text_Lambda([this] {
                        const int32 Cnt = CountCheckedRedirectors();
                        return Label(Cnt > 0 ? FString::Printf(TEXT("预览并修复重定向器 (%d)"), Cnt) : TEXT("预览并修复重定向器"));
                    })
                ]
            ]

            // Primary Action Button: Add / Move Checked Files
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "PrimaryButton")
                .ContentPadding(FMargin(14.0f, 5.5f))
                .IsEnabled_Lambda([this] { return !Target.IsEmpty() && CountCheckedMovable() > 0; })
                .ToolTipText_Lambda([this] {
                    if (Target.IsEmpty()) return Label(TEXT("请先选择或新建目标变更单"));
                    if (CountCheckedMovable() == 0) return Label(TEXT("请勾选至少一个可添加或移入的文件"));
                    return Label(FString::Printf(TEXT("确认后将勾选文件添加/移入变更单 #%s（不会自动提交）"), *Target));
                })
                .OnClicked(this, &SCheck::Move)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                    .Text_Lambda([this] {
                        const int32 Cnt = CountCheckedMovable();
                        if (!Target.IsEmpty() && Cnt > 0)
                        {
                            return Label(FString::Printf(TEXT("移入 #%s (%d)"), *Target, Cnt));
                        }
                        return Label(Cnt > 0 ? FString::Printf(TEXT("添加 / 移入勾选文件 (%d)"), Cnt) : TEXT("添加 / 移入勾选文件"));
                    })
                ]
            ];
    }

    // -------------------------------------------------------------------------
    // Row & Context Menu Construction
    // -------------------------------------------------------------------------
    TSharedRef<ITableRow> MakeRow(FEntry Row, const TSharedRef<STableViewBase>& Owner)
    {
        return SNew(SDependencyRow, Owner)
            .Item(Row)
            .OwnerPanel(SharedThis(this));
    }

    TSharedPtr<SWidget> BuildContextMenu()
    {
        if (!SelectedItem.IsValid()) return nullptr;
        FEntry Row = SelectedItem;
        const FString RowCl = Row->State.IsValid() ? Row->State->GetStringField(TEXT("cl")) : FString();

        FMenuBuilder MenuBuilder(true, nullptr);

        MenuBuilder.BeginSection("Selection", Label(TEXT("勾选操作")));
        if (Row->CanMove || Row->Redirect)
        {
            MenuBuilder.AddMenuEntry(
                Label(Row->Checked ? TEXT("取消勾选此项") : TEXT("勾选此项")),
                FText::GetEmpty(),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Check"),
                FUIAction(FExecuteAction::CreateLambda([Row] { Row->Checked = !Row->Checked; })));
        }
        if (!RowCl.IsEmpty())
        {
            MenuBuilder.AddMenuEntry(
                Label(FString::Printf(TEXT("勾选同一变更单 (%s) 的所有可移入项"), *RowCl)),
                FText::GetEmpty(),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "SourceControl.Changelist"),
                FUIAction(FExecuteAction::CreateLambda([this, RowCl] {
                    for (FEntry& It : Visible)
                    {
                        if (It->CanMove && It->State.IsValid() && It->State->GetStringField(TEXT("cl")) == RowCl)
                        {
                            It->Checked = true;
                        }
                    }
                })));
        }
        MenuBuilder.EndSection();

        MenuBuilder.BeginSection("Asset", Label(TEXT("资源操作")));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("定位到内容浏览器")),
            Label(TEXT("在内容浏览器中选中此资源")),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
            FUIAction(FExecuteAction::CreateLambda([this, Row] { SyncAssetToBrowser(Row); })));
        if (Row->Asset.IsValid() && !Row->Redirect)
        {
            MenuBuilder.AddMenuEntry(
                Label(TEXT("在编辑器中打开")),
                Label(TEXT("打开此资源的资产编辑器")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderOpen"),
                FUIAction(FExecuteAction::CreateLambda([this, Row] { OpenAssetEditor(Row); })));
        }
        if (Row->Dirty)
        {
            MenuBuilder.AddMenuEntry(
                Label(TEXT("保存此资源")),
                Label(TEXT("保存当前资源并重新检查依赖状态")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Save"),
                FUIAction(FExecuteAction::CreateLambda([this, Row] { SaveSinglePackage(Row); })));
        }
        MenuBuilder.AddMenuEntry(
            Label(TEXT("在资源管理器中显示")),
            Label(TEXT("打开此文件所在的磁盘文件夹")),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderOpen"),
            FUIAction(FExecuteAction::CreateLambda([Row] { FPlatformProcess::ExploreFolder(*Row->File); })));
        MenuBuilder.EndSection();

        MenuBuilder.BeginSection("Copy", Label(TEXT("复制信息")));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("复制资源包路径")),
            Label(Row->Package.ToString()),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
            FUIAction(FExecuteAction::CreateLambda([Row] { FPlatformApplicationMisc::ClipboardCopy(*Row->Package.ToString()); })));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("复制本地文件路径")),
            Label(Row->File),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
            FUIAction(FExecuteAction::CreateLambda([Row] { FPlatformApplicationMisc::ClipboardCopy(*Row->File); })));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("复制完整引用链")),
            FText::GetEmpty(),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
            FUIAction(FExecuteAction::CreateLambda([Row] { FPlatformApplicationMisc::ClipboardCopy(*Row->Chain); })));
        MenuBuilder.EndSection();

        return MenuBuilder.MakeWidget();
    }

    // -------------------------------------------------------------------------
    // Sorting & Filtering
    // -------------------------------------------------------------------------
    void SetFilter(EFilterMode NewFilter)
    {
        ActiveFilter = NewFilter;
        Filter();
    }

    EColumnSortMode::Type GetColumnSortMode(FName ColumnId) const
    {
        return SortColumn == ColumnId ? SortMode : EColumnSortMode::None;
    }

    void OnColumnSortModeChanged(const EColumnSortPriority::Type, const FName& ColumnId, const EColumnSortMode::Type NewSortMode)
    {
        if (SortColumn == ColumnId)
        {
            SortMode = (SortMode == EColumnSortMode::Ascending) ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
        }
        else
        {
            SortColumn = ColumnId;
            SortMode = NewSortMode;
        }
        ApplySort();
        if (List) List->RebuildList();
    }

    void ApplySort()
    {
        const bool bAsc = (SortMode == EColumnSortMode::Ascending);
        Visible.Sort([this, bAsc](const FEntry& A, const FEntry& B) {
            int32 Cmp = 0;
            if (SortColumn == ColStatus)
            {
                Cmp = (A->SeverityRank != B->SeverityRank) ? (A->SeverityRank - B->SeverityRank)
                    : A->Status.Compare(B->Status, ESearchCase::IgnoreCase);
            }
            else if (SortColumn == ColAsset)
            {
                Cmp = A->AssetName.Compare(B->AssetName, ESearchCase::IgnoreCase);
            }
            else if (SortColumn == ColP4)
            {
                const FString ClA = A->State.IsValid() ? A->State->GetStringField(TEXT("cl")) : FString();
                const FString ClB = B->State.IsValid() ? B->State->GetStringField(TEXT("cl")) : FString();
                Cmp = ClA.Compare(ClB, ESearchCase::IgnoreCase);
                if (Cmp == 0)
                {
                    const FString ActA = A->State.IsValid() ? A->State->GetStringField(TEXT("action")) : FString();
                    const FString ActB = B->State.IsValid() ? B->State->GetStringField(TEXT("action")) : FString();
                    Cmp = ActA.Compare(ActB, ESearchCase::IgnoreCase);
                }
            }

            if (Cmp == 0)
            {
                if (A->IsRoot != B->IsRoot) return A->IsRoot;
                Cmp = A->Package.ToString().Compare(B->Package.ToString(), ESearchCase::IgnoreCase);
            }
            return bAsc ? (Cmp < 0) : (Cmp > 0);
        });
    }

    void EvaluateRow(FEntry& Row) const
    {
        Row->Tags.Reset();
        Row->BlockReason.Reset();
        Row->HasBlockingError = false;
        Row->SeverityRank = 4;

        const FString Cl = Row->State->GetStringField(TEXT("cl"));
        const FString Op = Row->State->GetStringField(TEXT("op"));
        const FString P4Issue = Row->State->GetStringField(TEXT("issue"));

        if (Row->Dirty)
        {
            Row->Tags.Add({ TEXT("未保存"), EBadgeTone::Dirty });
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 1);
        }
        if (Row->Redirect)
        {
            Row->Tags.Add({ TEXT("重定向器"), EBadgeTone::Redirect });
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 2);
        }

        if (!P4Issue.IsEmpty())
        {
            TArray<FString> Parts;
            P4Issue.ParseIntoArray(Parts, TEXT(" · "), true);
            for (const FString& Part : Parts)
            {
                if (Part == TEXT("未入库"))
                {
                    Row->Tags.Add({ Part, EBadgeTone::Info });
                    Row->SeverityRank = FMath::Min(Row->SeverityRank, 3);
                }
                else if (Part == TEXT("未校验摘要"))
                {
                    Row->Tags.Add({ Part, EBadgeTone::Warning });
                    Row->SeverityRank = FMath::Min(Row->SeverityRank, 2);
                }
                else
                {
                    Row->Tags.Add({ Part, EBadgeTone::Danger });
                    Row->HasBlockingError = true;
                    Row->SeverityRank = 0;
                }
            }
        }

        if (!Cl.IsEmpty() && Cl != Target)
        {
            const FString ClLabel = (Cl == TEXT("default")) ? TEXT("在 Default") : TEXT("其他变更单");
            Row->Tags.Add({ ClLabel, EBadgeTone::Warning });
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 3);
        }

        Row->CanMove = !Row->Dirty && !Row->Redirect && (Target.IsEmpty() || Cl != Target) && !Op.IsEmpty();
        if (!Row->CanMove && !Row->Redirect) Row->Checked = false;

        if (Row->Tags.IsEmpty())
        {
            Row->Status.Reset();
            Row->HasIssue = false;
            Row->SeverityRank = 4;
        }
        else
        {
            TArray<FString> Texts;
            for (const FStatusTag& T : Row->Tags) Texts.Add(T.Text);
            Row->Status = FString::Join(Texts, TEXT(" · "));
            Row->HasIssue = true;
        }

        // Clear explanation when a row cannot be moved directly
        if (Row->Redirect)
        {
            Row->BlockReason = TEXT("重定向器需通过下方「预览并修复重定向器」单独处理");
        }
        else if (Row->Dirty)
        {
            Row->BlockReason = TEXT("存在未保存的改动，请先保存后再移入变更单");
        }
        else if (!Row->CanMove)
        {
            if (!Target.IsEmpty() && Cl == Target)
            {
                Row->BlockReason = TEXT("已在当前目标变更单中");
            }
            else if (!P4Issue.IsEmpty() && Op.IsEmpty())
            {
                Row->BlockReason = TEXT("存在阻塞状态（") + P4Issue + TEXT("），无法自动移入");
            }
            else if (Op.IsEmpty())
            {
                Row->BlockReason = TEXT("文件已同步且无本地待移入操作");
            }
        }
    }

    void Filter()
    {
        Visible.Reset();
        IssueCount = 0;
        MovableCount = 0;
        RedirectCount = 0;
        DirtyCount = 0;

        for (FEntry& Row : Items)
        {
            if (!Row->State.IsValid()) continue;
            EvaluateRow(Row);

            if (Row->HasIssue) ++IssueCount;
            if (Row->CanMove) ++MovableCount;
            if (Row->Redirect) ++RedirectCount;
            if (Row->Dirty) ++DirtyCount;

            bool bMatchMode = true;
            switch (ActiveFilter)
            {
            case EFilterMode::Issues:      bMatchMode = Row->HasIssue; break;
            case EFilterMode::Movable:     bMatchMode = Row->CanMove; break;
            case EFilterMode::Redirectors: bMatchMode = Row->Redirect; break;
            case EFilterMode::Dirty:       bMatchMode = Row->Dirty; break;
            case EFilterMode::All:         bMatchMode = true; break;
            }
            if (!bMatchMode) continue;

            if (!SearchQuery.IsEmpty())
            {
                const FString Cl = Row->State->GetStringField(TEXT("cl"));
                const FString Action = Row->State->GetStringField(TEXT("action"));
                const bool bHit =
                    Row->Package.ToString().Contains(SearchQuery, ESearchCase::IgnoreCase) ||
                    Row->AssetClass.Contains(SearchQuery, ESearchCase::IgnoreCase) ||
                    Row->Status.Contains(SearchQuery, ESearchCase::IgnoreCase) ||
                    Cl.Contains(SearchQuery, ESearchCase::IgnoreCase) ||
                    Action.Contains(SearchQuery, ESearchCase::IgnoreCase);
                if (!bHit) continue;
            }

            Visible.Add(Row);
        }

        ApplySort();

        if (List)
        {
            List->RebuildList();
            if (SelectedItem.IsValid() && Visible.Contains(SelectedItem))
            {
                List->SetSelection(SelectedItem, ESelectInfo::Direct);
            }
            else
            {
                SelectedItem.Reset();
            }
        }
        UpdateDetailPanel();
    }

    // -------------------------------------------------------------------------
    // Async P4 Execution & Actions
    // -------------------------------------------------------------------------
    void Run(const TArray<FEntry>& Files, bool Apply, FString Create = FString())
    {
        FJson Request = MakeShared<FJsonObject>();
        FJson Previous = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Paths;
        for (const FEntry& Row : Files)
        {
            Paths.Add(MakeShared<FJsonValueString>(Row->File));
            if (Apply) Previous->SetObjectField(Row->File, Row->State);
        }
        Request->SetArrayField(TEXT("files"), Paths);
        Request->SetStringField(TEXT("project"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
        Request->SetStringField(TEXT("target"), Target);
        if (Apply) Request->SetObjectField(TEXT("previous"), Previous);
        if (!Create.IsEmpty()) Request->SetStringField(TEXT("create"), Create);

        Busy = true;
        LastError.Reset();
        if (!Create.IsEmpty())
        {
            BusyMessage = TEXT("正在创建新变更单并刷新依赖状态…");
        }
        else if (Apply)
        {
            BusyMessage = FString::Printf(TEXT("正在核对并将 %d 个文件加入变更单 #%s…"), Files.Num(), *Target);
        }
        else
        {
            BusyMessage = FString::Printf(TEXT("正在查询 P4 状态并校验 %d 个本地文件…"), Files.Num());
        }

        const FString Script = FPaths::ConvertRelativePathToFull(IPluginManager::Get().FindPlugin(TEXT("P4DependencyCheck"))->GetBaseDir() / TEXT("Resources/check.py"));
        const FString Python = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/ThirdParty/Python3/Win64/python.exe"));
        const bool bCreatedCL = !Create.IsEmpty();

        TWeakPtr<SCheck> Weak = SharedThis(this);
        Async(EAsyncExecution::ThreadPool, [Weak, Script, Python, Request, Apply, bCreatedCL]()
        {
            FJson Result = Query(Request, Script, Python);
            AsyncTask(ENamedThreads::GameThread, [Weak, Result, Apply, bCreatedCL]()
            {
                if (auto Panel = Weak.Pin()) Panel->Receive(Result, Apply, bCreatedCL);
            });
        });
    }

    void Receive(FJson Result, bool Apply, bool bCreatedCL)
    {
        Busy = false;
        if (Result->HasField(TEXT("error")))
        {
            LastError = Result->GetStringField(TEXT("error"));
            FMessageDialog::Open(EAppMsgType::Ok, Label(LastError));
            if (Apply) Refresh();
            return;
        }
        if (bCreatedCL && Description.IsValid())
        {
            Description->SetText(FText::GetEmpty());
        }
        if (Apply)
        {
            Refresh();
            return;
        }

        Workspace = Result->GetStringField(TEXT("workspace"));
        Changes = Result->GetObjectField(TEXT("changes"));
        FJson Rows = Result->GetObjectField(TEXT("rows"));

        TSet<FString> RootChanges;
        for (FEntry& Row : Items)
        {
            if (Rows->HasField(Row->File))
            {
                Row->State = Rows->GetObjectField(Row->File);
                if (Row->IsRoot)
                {
                    const FString RootCl = Row->State->GetStringField(TEXT("cl"));
                    if (!RootCl.IsEmpty()) RootChanges.Add(RootCl);
                }
            }
        }

        Target = Result->GetStringField(TEXT("target"));
        if (Target.IsEmpty() && RootChanges.Num() == 1)
        {
            Target = RootChanges.Array()[0];
        }
        if (!Changes->HasField(Target)) Target.Reset();

        // Populate choices sorted by changelist number descending (newest first)
        Choices.Reset();
        for (const auto& Pair : Changes->Values)
        {
            Choices.Add(MakeShared<FString>(Pair.Key));
        }
        Choices.Sort([](const FChoice& A, const FChoice& B) {
            return FCString::Atoi64(**A) > FCString::Atoi64(**B);
        });

        Combo->ClearSelection();
        Combo->RefreshOptions();
        for (const FChoice& Option : Choices)
        {
            if (*Option == Target)
            {
                Combo->SetSelectedItem(Option);
                break;
            }
        }
        Filter();
    }

    FReply Refresh()
    {
        if (Registry().IsLoadingAssets())
        {
            LastError = TEXT("资源注册表正在扫描，请稍后点击「重新检查」");
            return FReply::Handled();
        }
        LastError.Reset();
        SelectedItem.Reset();
        Visible.Reset();
        if (List) List->RebuildList();
        UpdateDetailPanel();

        Items = Collect(Roots);
        if (Items.IsEmpty())
        {
            LastError = TEXT("请选择项目 Content 或项目插件中的资源");
        }
        else
        {
            Run(Items, false);
        }
        return FReply::Handled();
    }

    FReply CreateChangelist()
    {
        if (!Description.IsValid()) return FReply::Handled();
        const FString Desc = Description->GetText().ToString().TrimStartAndEnd();
        if (Desc.IsEmpty()) return FReply::Handled();
        if (Desc.Contains(TEXT("\n")) || Desc.Contains(TEXT("\r")))
        {
            FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("请输入单行变更单描述。")));
            return FReply::Handled();
        }
        if (FMessageDialog::Open(EAppMsgType::YesNo, Label(TEXT("确认在工作区 ") + Workspace + TEXT(" 中创建空变更单？\n\n") + Desc)) == EAppReturnType::Yes)
        {
            Run(Items, false, Desc);
        }
        return FReply::Handled();
    }

    FReply SaveAllDirty()
    {
        TArray<UPackage*> DirtyPackages;
        for (const FEntry& Row : Items)
        {
            if (!Row->Dirty) continue;
            if (UPackage* Pkg = FindPackage(nullptr, *Row->Package.ToString()))
            {
                if (Pkg->IsDirty()) DirtyPackages.AddUnique(Pkg);
            }
        }
        if (DirtyPackages.Num() > 0)
        {
            FEditorFileUtils::PromptForCheckoutAndSave(DirtyPackages, /*bCheckDirty=*/true, /*bPromptToSave=*/true);
            Refresh();
        }
        return FReply::Handled();
    }

    FReply Move()
    {
        TArray<FEntry> Selected;
        FString Preview;
        constexpr int32 MaxPreviewLines = 24;
        for (const FEntry& Row : Items)
        {
            if (!Row->Checked || !Row->CanMove) continue;
            Selected.Add(Row);
            if (Selected.Num() <= MaxPreviewLines)
            {
                const FString Op = Row->State->GetStringField(TEXT("op"));
                const FString CurCl = Row->State->GetStringField(TEXT("cl"));
                Preview += FString::Printf(TEXT("\n[%s]  %s%s"),
                    *Op,
                    *Row->Package.ToString(),
                    CurCl.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("  (原: %s)"), *CurCl));
            }
        }
        if (Selected.Num() > MaxPreviewLines)
        {
            Preview += FString::Printf(TEXT("\n… 以及其余 %d 个文件"), Selected.Num() - MaxPreviewLines);
        }

        if (Selected.IsEmpty() || Target.IsEmpty())
        {
            FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("请选择目标变更单并勾选可添加或移入的文件。重定向器请单独修复。")));
        }
        else if (FMessageDialog::Open(EAppMsgType::YesNo,
            Label(FString::Printf(TEXT("确认将以下 %d 个文件加入 %s / #%s？不会提交。\n%s"),
                Selected.Num(), *Workspace, *Target, *Preview))) == EAppReturnType::Yes)
        {
            Run(Selected, true);
        }
        return FReply::Handled();
    }

    FReply Fix()
    {
        if (Registry().IsLoadingAssets() || !ISourceControlModule::Get().IsEnabled()
            || ISourceControlModule::Get().GetProvider().GetName() != FName(TEXT("Perforce"))
            || !ISourceControlModule::Get().GetProvider().IsAvailable())
        {
            FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("请连接 UE 的 Perforce 并等待资源扫描完成。")));
            return FReply::Handled();
        }

        TArray<FAssetData> Redirectors;
        TSet<FName> Affected;
        FString Preview;
        for (const FEntry& Row : Items)
        {
            if (!Row->Checked || !Row->Redirect) continue;
            Redirectors.Add(Row->Asset);
            Preview += TEXT("\n• ") + Row->Package.ToString();
            TArray<FName> Refs;
            Registry().GetReferencers(Row->Package, Refs, UE::AssetRegistry::EDependencyCategory::Package);
            Affected.Append(Refs);
        }
        if (Redirectors.IsEmpty()) return FReply::Handled();

        Preview += FString::Printf(TEXT("\n\n可能签出并保存的引用方（共 %d 个，包括未选中的资源）："), Affected.Num());
        int32 ShownRefs = 0;
        constexpr int32 MaxPreviewRefs = 20;
        for (FName Name : Affected)
        {
            if (ShownRefs < MaxPreviewRefs)
            {
                Preview += TEXT("\n• ") + Name.ToString();
                UPackage* Package = FindPackage(nullptr, *Name.ToString());
                if (Package && Package->IsDirty()) Preview += TEXT("  [含未保存的改动]");
            }
            ++ShownRefs;
        }
        if (Affected.Num() > MaxPreviewRefs)
        {
            Preview += FString::Printf(TEXT("\n… 以及其余 %d 个引用方"), Affected.Num() - MaxPreviewRefs);
        }
        Preview += TEXT("\n\nUE 将提示签出和清理，签出结果可能在 Default。继续吗？");

        if (FMessageDialog::Open(EAppMsgType::YesNo, Label(TEXT("修复下列重定向器：") + Preview)) != EAppReturnType::Yes)
        {
            return FReply::Handled();
        }

        TArray<UObjectRedirector*> Objects;
        for (const FAssetData& Asset : Redirectors)
        {
            UObjectRedirector* Object = Cast<UObjectRedirector>(Asset.GetAsset());
            if (!Object || !Object->DestinationObject)
            {
                FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("重定向器或目标加载失败，请重新检查。")));
                return FReply::Handled();
            }
            Objects.Add(Object);
        }
        FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().FixupReferencers(
            Objects, true, ERedirectFixupMode::PromptForDeletingRedirectors);
        Refresh();
        return FReply::Handled();
    }
};

// -----------------------------------------------------------------------------
// SDependencyRow Implementation
// -----------------------------------------------------------------------------
void SDependencyRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
{
    Item = InArgs._Item;
    OwnerPanel = InArgs._OwnerPanel;
    SMultiColumnTableRow<FEntry>::Construct(
        FSuperRowType::FArguments()
        .Style(FAppStyle::Get(), "TableView.AlternatingRow")
        .Padding(FMargin(0.0f, 3.0f)),
        InOwnerTable);
}

TSharedRef<SWidget> SDependencyRow::GenerateWidgetForColumn(const FName& ColumnName)
{
    if (!Item.IsValid()) return SNullWidget::NullWidget;

    if (ColumnName == ColCheck)
    {
        const bool bSelectable = Item->CanMove || Item->Redirect;
        FString Tip = bSelectable
            ? (Item->Redirect ? TEXT("勾选后可使用「预览并修复重定向器」") : TEXT("勾选后可将此文件添加/移入目标变更单"))
            : Item->BlockReason;

        return SNew(SBox)
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Center)
            [
                SNew(SCheckBox)
                .IsEnabled(bSelectable)
                .ToolTipText(Tip.IsEmpty() ? FText::GetEmpty() : Label(Tip))
                .IsChecked_Lambda([Entry = Item] { return Entry->Checked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([Entry = Item](ECheckBoxState V) { Entry->Checked = (V == ECheckBoxState::Checked); })
            ];
    }

    if (ColumnName == ColStatus)
    {
        TSharedRef<SWrapBox> TagWrap = SNew(SWrapBox)
            .UseAllottedSize(true)
            .InnerSlotPadding(FVector2D(4.0f, 3.0f));

        if (Item->Tags.IsEmpty())
        {
            TagWrap->AddSlot()
            [
                MakeBadge(TEXT("正常"), EBadgeTone::Success, 8.5f)
            ];
        }
        else
        {
            for (const FStatusTag& StatusTag : Item->Tags)
            {
                TagWrap->AddSlot()
                [
                    MakeBadge(StatusTag.Text, StatusTag.Tone, 8.5f, Item->BlockReason)
                ];
            }
        }

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(6.0f, 2.0f))
            [
                TagWrap
            ];
    }

    if (ColumnName == ColAsset)
    {
        TSharedRef<SHorizontalBox> TopLine = SNew(SHorizontalBox);
        if (Item->IsRoot)
        {
            TopLine->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [
                MakeBadge(TEXT("选中"), EBadgeTone::Root, 8.0f, TEXT("初始选中的根资源"))
            ];
        }
        TopLine->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
        [
            SNew(STextBlock)
            .Text(Label(Item->AssetName))
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.2f))
            .ColorAndOpacity(FLinearColor(0.92f, 0.94f, 0.98f, 1.0f))
            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
        ];
        if (!Item->AssetClass.IsEmpty())
        {
            TopLine->AddSlot().AutoWidth().VAlign(VAlign_Center)
            [
                MakeBadge(Item->AssetClass, Item->Redirect ? EBadgeTone::Redirect : EBadgeTone::Neutral, 7.8f)
            ];
        }

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(8.0f, 2.0f))
            .ToolTipText(Label(Item->Package.ToString() + TEXT("\n\n引用链：\n") + Item->Chain))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    TopLine
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 1.5f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(Item->FolderPath))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.2f))
                    .ColorAndOpacity(FLinearColor(0.52f, 0.56f, 0.65f, 1.0f))
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
            ];
    }

    if (ColumnName == ColP4)
    {
        const FString Action = Item->State.IsValid() ? Item->State->GetStringField(TEXT("action")) : FString();
        const FString Cl = Item->State.IsValid() ? Item->State->GetStringField(TEXT("cl")) : FString();
        const FString TargetCl = OwnerPanel.IsValid() ? OwnerPanel.Pin()->GetTargetCL() : FString();

        TSharedRef<SHorizontalBox> P4Box = SNew(SHorizontalBox);
        if (!Action.IsEmpty())
        {
            const EBadgeTone ActionTone = (Action == TEXT("add")) ? EBadgeTone::Info
                : (Action == TEXT("edit")) ? EBadgeTone::Warning : EBadgeTone::Danger;
            P4Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [
                MakeBadge(Action, ActionTone, 8.0f)
            ];
        }

        FString ClText;
        FLinearColor ClColor(0.65f, 0.70f, 0.78f, 1.0f);
        if (!Cl.IsEmpty())
        {
            ClText = (Cl == TEXT("default")) ? TEXT("Default") : (TEXT("#") + Cl);
            if (!TargetCl.IsEmpty() && Cl == TargetCl)
            {
                ClColor = FLinearColor(0.30f, 0.88f, 0.54f, 1.0f);
            }
            else if (Cl == TEXT("default"))
            {
                ClColor = FLinearColor(1.0f, 0.74f, 0.28f, 1.0f);
            }
            else
            {
                ClColor = FLinearColor(0.86f, 0.88f, 0.94f, 1.0f);
            }
        }
        else if (Action.IsEmpty())
        {
            ClText = Item->CanMove ? TEXT("未入库") : TEXT("已入库");
            ClColor = Item->CanMove ? FLinearColor(0.32f, 0.78f, 1.0f, 1.0f) : FLinearColor(0.48f, 0.52f, 0.60f, 1.0f);
        }

        P4Box->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
        [
            SNew(STextBlock)
            .Text(Label(ClText))
            .Font(FCoreStyle::GetDefaultFontStyle(!Cl.IsEmpty() ? "Bold" : "Regular", 8.8f))
            .ColorAndOpacity(ClColor)
            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
        ];

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(6.0f, 2.0f))
            [
                P4Box
            ];
    }

    if (ColumnName == ColActions)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ToolTipText(Label(TEXT("在内容浏览器中定位")))
                .OnClicked_Lambda([WeakPanel = OwnerPanel, Entry = Item] {
                    if (auto Panel = WeakPanel.Pin()) Panel->SyncAssetToBrowser(Entry);
                    return FReply::Handled();
                })
                [
                    SNew(SImage)
                    .Image(FAppStyle::GetBrush("Icons.Search"))
                    .DesiredSizeOverride(FVector2D(13.0f, 13.0f))
                    .ColorAndOpacity(FSlateColor::UseForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ToolTipText(Label(TEXT("打开资源")))
                .Visibility((Item->Asset.IsValid() && !Item->Redirect) ? EVisibility::Visible : EVisibility::Collapsed)
                .OnClicked_Lambda([WeakPanel = OwnerPanel, Entry = Item] {
                    if (auto Panel = WeakPanel.Pin()) Panel->OpenAssetEditor(Entry);
                    return FReply::Handled();
                })
                [
                    SNew(SImage)
                    .Image(FAppStyle::GetBrush("Icons.FolderOpen"))
                    .DesiredSizeOverride(FVector2D(13.0f, 13.0f))
                    .ColorAndOpacity(FSlateColor::UseForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ToolTipText(Label(TEXT("保存此未保存资源")))
                .Visibility(Item->Dirty ? EVisibility::Visible : EVisibility::Collapsed)
                .OnClicked_Lambda([WeakPanel = OwnerPanel, Entry = Item] {
                    if (auto Panel = WeakPanel.Pin()) Panel->SaveSinglePackage(Entry);
                    return FReply::Handled();
                })
                [
                    SNew(SImage)
                    .Image(FAppStyle::GetBrush("Icons.Save"))
                    .DesiredSizeOverride(FVector2D(13.0f, 13.0f))
                    .ColorAndOpacity(FLinearColor(1.0f, 0.62f, 0.28f, 1.0f))
                ]
            ];
    }

    return SNullWidget::NullWidget;
}
}

// -----------------------------------------------------------------------------
// Module Registration
// -----------------------------------------------------------------------------
class FP4DependencyCheckModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        FString Probe;
        if (IsRunningCommandlet() && FParse::Value(FCommandLine::Get(), TEXT("P4CheckProbe="), Probe))
        {
            {
                using namespace P4Dependencies;
                Registry().SearchAllAssets(true);
                TArray<TSharedPtr<FJsonValue>> Files;
                for (auto Row : Collect({FName(*Probe)}))
                {
                    UE_LOG(LogTemp, Display, TEXT("P4CheckProbe %s %s"), Row->Redirect ? TEXT("redirect") : TEXT("asset"), *Row->File);
                    Files.Add(MakeShared<FJsonValueString>(Row->File));
                }
                FJson Request = MakeShared<FJsonObject>();
                Request->SetArrayField(TEXT("files"), Files);
                Request->SetStringField(TEXT("project"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
                const FString Base = IPluginManager::Get().FindPlugin(TEXT("P4DependencyCheck"))->GetBaseDir();
                FJson Result = Query(Request, FPaths::ConvertRelativePathToFull(Base / TEXT("Resources/check.py")),
                    FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/ThirdParty/Python3/Win64/python.exe")));
                if (Result->HasField(TEXT("error")))
                {
                    UE_LOG(LogTemp, Display, TEXT("P4CheckProbe ERROR %s"), *Result->GetStringField(TEXT("error")));
                }
                else
                {
                    auto Rows = Result->GetObjectField(TEXT("rows"));
                    for (const auto& File : Files)
                    {
                        auto Row = Rows->GetObjectField(File->AsString());
                        UE_LOG(LogTemp, Display, TEXT("P4CheckProbe result %s %s %s"), *Row->GetStringField(TEXT("issue")), *Row->GetStringField(TEXT("cl")), *File->AsString());
                    }
                    UE_LOG(LogTemp, Display, TEXT("P4CheckProbe complete %s %d"), *Result->GetStringField(TEXT("workspace")), Files.Num());
                }
            }
        }
        if (IsRunningCommandlet()) return;
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FP4DependencyCheckModule::Register));
    }

    void Register()
    {
        FToolMenuOwnerScoped Owner(this);
        auto* Menu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu");
        Menu->FindOrAddSection("GetAssetActions").AddDynamicEntry("P4DependencyCheck", FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
        {
            auto* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>();
            if (!Context) return;
            TArray<FName> Roots;
            for (const FAssetData& Asset : Context->SelectedAssets) Roots.AddUnique(Asset.PackageName);
            if (Roots.IsEmpty()) return;

            Section.AddMenuEntry(
                "CheckP4Dependencies",
                P4Dependencies::Label(TEXT("P4 依赖检查")),
                P4Dependencies::Label(TEXT("检查选中资源及其递归依赖的 Perforce 状态")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "SourceControl.Changelist"),
                FUIAction(FExecuteAction::CreateLambda([Roots] {
                    const FString Suffix = (Roots.Num() == 1)
                        ? (TEXT(" - ") + FPackageName::GetShortName(Roots[0].ToString()))
                        : FString::Printf(TEXT(" - %d 个资源"), Roots.Num());

                    auto Window = SNew(SWindow)
                        .Title(P4Dependencies::Label(TEXT("P4 依赖检查") + Suffix))
                        .ClientSize(FVector2D(1240.0f, 760.0f))
                        .MinWidth(920.0f)
                        .MinHeight(560.0f)
                        .SizingRule(ESizingRule::UserSized)
                        [
                            SNew(P4Dependencies::SCheck, Roots)
                        ];
                    FSlateApplication::Get().AddWindow(Window);
                })));
        }));
    }

    virtual void ShutdownModule() override
    {
        if (!IsRunningCommandlet())
        {
            UToolMenus::UnRegisterStartupCallback(this);
            UToolMenus::UnregisterOwner(this);
        }
    }
};

IMPLEMENT_MODULE(FP4DependencyCheckModule, P4DependencyCheck)

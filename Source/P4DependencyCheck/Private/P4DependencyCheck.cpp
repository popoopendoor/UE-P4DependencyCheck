#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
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
// Minimalist Editor-Native Style Tokens (Apple HIG × UE5 Default Theme)
// -----------------------------------------------------------------------------
enum class EStatusTone : uint8
{
    Ok,
    Attention,
    Error
};

struct FThemeBrushes
{
    FSlateRoundedBoxBrush SurfaceContainer;
    FSlateRoundedBoxBrush SegmentedTrack;
    FSlateRoundedBoxBrush SegmentedActive;
    FSlateRoundedBoxBrush SegmentedIdle;
    FSlateRoundedBoxBrush SubtleTag;
    FSlateRoundedBoxBrush HairlineBanner;
    FSlateRoundedBoxBrush StatusDot;

    FThemeBrushes()
        : SurfaceContainer(FStyleColors::Recessed, 6.0f, FStyleColors::InputOutline, 1.0f)
        , SegmentedTrack(FStyleColors::Recessed, 6.0f, FStyleColors::InputOutline, 1.0f)
        , SegmentedActive(FStyleColors::Hover, 4.5f)
        , SegmentedIdle(FStyleColors::Transparent, 4.5f)
        , SubtleTag(FStyleColors::Hover, 3.0f)
        , HairlineBanner(FStyleColors::Dropdown, 6.0f, FStyleColors::InputOutline, 1.0f)
        , StatusDot(FStyleColors::White, 3.5f, FVector2f(7.0f, 7.0f))
    {}

    static FSlateColor GetDotColor(EStatusTone Tone)
    {
        switch (Tone)
        {
        case EStatusTone::Ok:        return FStyleColors::Success;
        case EStatusTone::Attention: return FStyleColors::Warning;
        case EStatusTone::Error:     return FStyleColors::Error;
        default:                     return FStyleColors::Foreground;
        }
    }
};

static const FThemeBrushes& Theme()
{
    static const FThemeBrushes Instance;
    return Instance;
}

static TSharedRef<SWidget> MakeStatusDot(EStatusTone Tone)
{
    return SNew(SImage)
        .Image(&Theme().StatusDot)
        .DesiredSizeOverride(FVector2D(7.0f, 7.0f))
        .ColorAndOpacity(FThemeBrushes::GetDotColor(Tone));
}

static TSharedRef<SWidget> MakeSubtlePill(const FString& Text, const FString& ToolTip = FString())
{
    return SNew(SBorder)
        .BorderImage(&Theme().SubtleTag)
        .Padding(FMargin(5.0f, 1.0f))
        .ToolTipText(ToolTip.IsEmpty() ? FText::GetEmpty() : Label(ToolTip))
        [
            SNew(STextBlock)
            .Text(Label(Text))
            .Font(FCoreStyle::GetDefaultFontStyle("Regular", 7.8f))
            .ColorAndOpacity(FSlateColor::UseSubduedForeground())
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
    EStatusTone StatusTone = EStatusTone::Ok;
    FAssetData Asset;
    FJson State;

    bool IsRoot = false;
    bool Checked = false;
    bool CanMove = false;
    bool Redirect = false;
    bool Dirty = false;
    bool HasIssue = false;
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
// Forward Declaration & Minimalist Table Row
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
            .BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
            .Padding(FMargin(18.0f, 16.0f, 18.0f, 14.0f))
            [
                SNew(SVerticalBox)

                // 1. Quiet Header + Apple-Style Segmented Control
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 12.0f)
                [
                    BuildHeader()
                ]

                // 2. Inline Busy Strip (collapsed when idle)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 10.0f)
                [
                    SNew(SBorder)
                    .BorderImage(&Theme().HairlineBanner)
                    .Padding(FMargin(12.0f, 7.0f))
                    .Visibility_Lambda([this] { return Busy ? EVisibility::Visible : EVisibility::Collapsed; })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 9.0f, 0.0f)
                        [
                            SNew(SCircularThrobber).Radius(7.0f)
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] { return Label(BusyMessage); })
                            .ColorAndOpacity(FStyleColors::Foreground)
                        ]
                    ]
                ]

                // 3. Inline Error Strip (collapsed when no error)
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 10.0f)
                [
                    SNew(SBorder)
                    .BorderImage(&Theme().HairlineBanner)
                    .Padding(FMargin(12.0f, 7.0f))
                    .Visibility_Lambda([this] { return LastError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                        [
                            MakeStatusDot(EStatusTone::Error)
                        ]
                        + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                        [
                            SNew(STextBlock)
                            .Text_Lambda([this] { return Label(LastError); })
                            .ColorAndOpacity(FStyleColors::Error)
                            .AutoWrapText(true)
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
                        [
                            SNew(SButton)
                            .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                            .ToolTipText(Label(TEXT("关闭提示")))
                            .OnClicked_Lambda([this] { LastError.Reset(); return FReply::Handled(); })
                            [
                                SNew(SImage)
                                .Image(FAppStyle::GetBrush("Icons.X"))
                                .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                            ]
                        ]
                    ]
                ]

                // 4. Flat Toolbar: Target Changelist + Create New
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 10.0f)
                [
                    SNew(SBox)
                    .IsEnabled_Lambda([this] { return !Busy; })
                    [
                        BuildChangelistBar()
                    ]
                ]

                // 5. Flat Toolbar: Search + Minimal Batch Selection Actions
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 10.0f)
                [
                    SNew(SBox)
                    .IsEnabled_Lambda([this] { return !Busy; })
                    [
                        BuildSearchAndSelectionBar()
                    ]
                ]

                // 6. Main Resizable Content: Table + Reference Chain Detail
                + SVerticalBox::Slot().FillHeight(1.0f)
                [
                    SNew(SSplitter)
                    .Orientation(Orient_Vertical)
                    .PhysicalSplitterHandleSize(8.0f)
                    + SSplitter::Slot().Value(0.74f).MinSize(180.0f)
                    [
                        BuildListSurface()
                    ]
                    + SSplitter::Slot().Value(0.26f).MinSize(105.0f)
                    [
                        BuildDetailSurface()
                    ]
                ]

                // 7. Hairline Divider + macOS-Sheet Style Footer
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 12.0f, 0.0f, 10.0f)
                [
                    SNew(SSeparator).Thickness(1.0f)
                ]
                + SVerticalBox::Slot().AutoHeight()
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

    int32 IssueCount = 0;
    int32 MovableCount = 0;
    int32 RedirectCount = 0;
    int32 DirtyCount = 0;

    // -------------------------------------------------------------------------
    // Dynamic Counts
    // -------------------------------------------------------------------------
    int32 CountCheckedMovable() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items) if (Row->Checked && Row->CanMove) ++Count;
        return Count;
    }

    int32 CountCheckedRedirectors() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items) if (Row->Checked && Row->Redirect) ++Count;
        return Count;
    }

    int32 CountTotalChecked() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Items) if (Row->Checked) ++Count;
        return Count;
    }

    int32 CountVisibleMovable() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Visible) if (Row->CanMove) ++Count;
        return Count;
    }

    int32 CountVisibleRedirectors() const
    {
        int32 Count = 0;
        for (const FEntry& Row : Visible) if (Row->Redirect) ++Count;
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
            if (Row->CanMove || Row->Redirect) Row->Checked = bCheck;
        }
    }

    FString GetChangeDescription(const FString& Id) const
    {
        if (!Changes.IsValid() || Id.IsEmpty() || !Changes->HasField(Id)) return FString();
        return Changes->GetStringField(Id);
    }

    // -------------------------------------------------------------------------
    // Minimalist UI Builders
    // -------------------------------------------------------------------------
    TSharedRef<SWidget> MakeSegmentItem(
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
                    return ActiveFilter == Mode ? &Theme().SegmentedActive : &Theme().SegmentedIdle;
                })
                .Padding(FMargin(10.0f, 4.5f))
                [
                    SNew(STextBlock)
                    .Text_Lambda([Title, CountGetter] {
                        return Label(FString::Printf(TEXT("%s %d"), *Title, CountGetter()));
                    })
                    .Font_Lambda([this, Mode] {
                        return FCoreStyle::GetDefaultFontStyle(ActiveFilter == Mode ? "Bold" : "Regular", 8.8f);
                    })
                    .ColorAndOpacity_Lambda([this, Mode] {
                        return ActiveFilter == Mode
                            ? FStyleColors::ForegroundHover
                            : FSlateColor::UseSubduedForeground();
                    })
                ]
            ];
    }

    TSharedRef<SWidget> BuildHeader()
    {
        return SNew(SHorizontalBox)
            // Left: Clean Title + Quiet Inline Summary
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("P4 依赖检查")))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 12.5f))
                    .ColorAndOpacity(FStyleColors::ForegroundHover)
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 3.0f, 0.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    .Text_Lambda([this] {
                        const FString Ws = Workspace.IsEmpty() ? TEXT("连接中…") : Workspace;
                        return Label(FString::Printf(
                            TEXT("%s  ·  选中 %d  ·  总计 %d  ·  需关注 %d  ·  依据已保存的项目资源"),
                            *Ws, Roots.Num(), Items.Num(), IssueCount));
                    })
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
            ]

            // Right: Single Cohesive Apple-Style Segmented Control
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
            [
                SNew(SBorder)
                .BorderImage(&Theme().SegmentedTrack)
                .Padding(2.0f)
                .IsEnabled_Lambda([this] { return !Busy; })
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        MakeSegmentItem(EFilterMode::Issues, TEXT("需关注"), [this] { return IssueCount; })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        MakeSegmentItem(EFilterMode::Movable, TEXT("可移入"), [this] { return MovableCount; })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        MakeSegmentItem(EFilterMode::Redirectors, TEXT("重定向器"), [this] { return RedirectCount; },
                            TAttribute<EVisibility>::CreateLambda([this] {
                                return (RedirectCount > 0 || ActiveFilter == EFilterMode::Redirectors)
                                    ? EVisibility::Visible : EVisibility::Collapsed;
                            }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        MakeSegmentItem(EFilterMode::Dirty, TEXT("未保存"), [this] { return DirtyCount; },
                            TAttribute<EVisibility>::CreateLambda([this] {
                                return (DirtyCount > 0 || ActiveFilter == EFilterMode::Dirty)
                                    ? EVisibility::Visible : EVisibility::Collapsed;
                            }))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        MakeSegmentItem(EFilterMode::All, TEXT("全部"), [this] { return Items.Num(); })
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildChangelistBar()
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(STextBlock)
                .Text(Label(TEXT("目标变更单")))
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9.0f))
                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
            ]
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SAssignNew(Combo, SComboBox<FChoice>)
                .OptionsSource(&Choices)
                .ToolTipText_Lambda([this] {
                    return Target.IsEmpty()
                        ? Label(TEXT("选择要加入的 P4 待提交变更单"))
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
                                SNew(STextBlock)
                                .Text(Label(TEXT("#") + Id))
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                                .ColorAndOpacity(FStyleColors::ForegroundHover)
                            ]
                            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                            [
                                SNew(STextBlock)
                                .Text(Label(FullDesc.IsEmpty() ? TEXT("(无描述)") : FullDesc))
                                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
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
                        .ColorAndOpacity(FStyleColors::ForegroundHover)
                        .Visibility_Lambda([this] { return Target.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .Text_Lambda([this] {
                            if (Target.IsEmpty()) return Label(TEXT("请选择目标变更单…"));
                            const FString Desc = GetChangeDescription(Target);
                            return Label(Desc.IsEmpty() ? TEXT("(无描述)") : Desc);
                        })
                        .ColorAndOpacity_Lambda([this] {
                            return Target.IsEmpty()
                                ? FSlateColor::UseSubduedForeground()
                                : FStyleColors::Foreground;
                        })
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]
                ]
            ]

            // Subtle spacing before Create New Changelist
            + SHorizontalBox::Slot().AutoWidth().Padding(10.0f, 0.0f)
            [
                SNullWidget::NullWidget
            ]

            + SHorizontalBox::Slot().FillWidth(0.62f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
            [
                SAssignNew(Description, SEditableTextBox)
                .HintText(Label(TEXT("新建变更单描述（回车创建）…")))
                .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitType) {
                    if (CommitType == ETextCommit::OnEnter) CreateChangelist();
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
                .ToolTipText(Label(TEXT("在当前工作区创建一个空变更单并自动选中")))
                .OnClicked(this, &SCheck::CreateChangelist)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("Icons.Plus"))
                        .DesiredSizeOverride(FVector2D(11.0f, 11.0f))
                        .ColorAndOpacity(FSlateColor::UseForeground())
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Text(Label(TEXT("新建")))
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildSearchAndSelectionBar()
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
            [
                SAssignNew(SearchBox, SSearchBox)
                .HintText(Label(TEXT("搜索资源名、路径、类型、状态或变更单…")))
                .OnTextChanged_Lambda([this](const FText& NewText) {
                    SearchQuery = NewText.ToString().TrimStartAndEnd();
                    Filter();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ContentPadding(FMargin(8.0f, 4.0f))
                .IsEnabled_Lambda([this] { return CountVisibleMovable() > 0; })
                .ToolTipText(Label(TEXT("勾选当前列表中所有可添加或移入的文件")))
                .OnClicked_Lambda([this] {
                    for (FEntry& Row : Visible) if (Row->CanMove) Row->Checked = true;
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("全选可移入")))
                    .ColorAndOpacity(FSlateColor::UseForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ContentPadding(FMargin(8.0f, 4.0f))
                .Visibility_Lambda([this] { return RedirectCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                .IsEnabled_Lambda([this] { return CountVisibleRedirectors() > 0; })
                .ToolTipText(Label(TEXT("勾选当前列表中所有重定向器")))
                .OnClicked_Lambda([this] {
                    for (FEntry& Row : Visible) if (Row->Redirect) Row->Checked = true;
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("全选重定向器")))
                    .ColorAndOpacity(FSlateColor::UseForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ContentPadding(FMargin(8.0f, 4.0f))
                .IsEnabled_Lambda([this] { return CountTotalChecked() > 0; })
                .ToolTipText(Label(TEXT("取消全部勾选")))
                .OnClicked_Lambda([this] {
                    for (FEntry& Row : Items) Row->Checked = false;
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("清空勾选")))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                ]
            ];
    }

    TSharedRef<SWidget> BuildListSurface()
    {
        return SNew(SBorder)
            .BorderImage(&Theme().SurfaceContainer)
            .Padding(1.0f)
            [
                SNew(SOverlay)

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
                        .FillWidth(0.25f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColStatus)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColAsset)
                        .DefaultLabel(Label(TEXT("资源")))
                        .FillWidth(0.51f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColAsset)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColP4)
                        .DefaultLabel(Label(TEXT("P4 变更单")))
                        .FillWidth(0.17f)
                        .SortMode(this, &SCheck::GetColumnSortMode, ColP4)
                        .OnSort(this, &SCheck::OnColumnSortModeChanged)
                        + SHeaderRow::Column(ColActions)
                        .DefaultLabel(Label(TEXT("")))
                        .FixedWidth(74.0f)
                        .HAlignHeader(HAlign_Center)
                    )
                ]

                // Minimalist Empty State
                + SOverlay::Slot()
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                [
                    SNew(SVerticalBox)
                    .Visibility_Lambda([this] {
                        return (!Busy && Visible.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 6.0f)
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 10.0f))
                        .ColorAndOpacity(FStyleColors::Foreground)
                        .Text_Lambda([this] {
                            if (Items.IsEmpty()) return Label(TEXT("未找到可检查的项目资源"));
                            if (IssueCount == 0 && ActiveFilter == EFilterMode::Issues && SearchQuery.IsEmpty())
                            {
                                return Label(FString::Printf(TEXT("全部 %d 个依赖资源状态正常"), Items.Num()));
                            }
                            return Label(TEXT("没有符合当前筛选条件的资源"));
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                    [
                        SNew(SButton)
                        .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                        .Visibility_Lambda([this] { return Items.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                        .OnClicked_Lambda([this] {
                            ActiveFilter = EFilterMode::All;
                            SearchQuery.Reset();
                            if (SearchBox) SearchBox->SetText(FText::GetEmpty());
                            Filter();
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock)
                            .Text(Label(TEXT("显示全部资源")))
                            .ColorAndOpacity(FStyleColors::Primary)
                        ]
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> BuildDetailSurface()
    {
        return SNew(SBorder)
            .BorderImage(&Theme().SurfaceContainer)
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
                SNew(SBox)
                .HAlign(HAlign_Center)
                .VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(Label(TEXT("单击任意资源查看完整引用链  ·  双击定位到内容浏览器  ·  右键查看更多操作")))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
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
            const float LeftIndent = FMath::Min(i * 16.0f, 128.0f);

            ChainBox->AddSlot()
            .AutoHeight()
            .Padding(LeftIndent, 0.5f, 0.0f, 0.5f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ContentPadding(FMargin(6.0f, 2.5f))
                .ToolTipText(Label(TEXT("点击跳转：") + StepPkgStr))
                .OnClicked_Lambda([this, StepPkg] {
                    JumpToPackage(StepPkg);
                    return FReply::Handled();
                })
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
                    [
                        SNew(STextBlock)
                        .Text(Label(i == 0 ? TEXT("·") : TEXT("↳")))
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                    [
                        SNew(STextBlock)
                        .Text(Label(StepName))
                        .Font(FCoreStyle::GetDefaultFontStyle(bIsLast ? "Bold" : "Regular", 8.8f))
                        .ColorAndOpacity(bIsLast ? FStyleColors::ForegroundHover : FStyleColors::Foreground)
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .Text(Label(StepFolder))
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.2f))
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]
                ]
            ];
        }

        DetailContainer->SetContent(
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 6.0f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(FString::Printf(TEXT("引用链（%d 级）"), Row->ChainPackages.Num())))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
                    .ColorAndOpacity(FStyleColors::Foreground)
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(4.0f, 0.0f)
                [
                    SNew(STextBlock)
                    .Text(Label(Row->BlockReason.IsEmpty() ? Row->File : Row->BlockReason))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.3f))
                    .ColorAndOpacity(Row->BlockReason.IsEmpty()
                        ? FSlateColor::UseSubduedForeground()
                        : (Row->StatusTone == EStatusTone::Error ? FStyleColors::Error : FStyleColors::Warning))
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    .ToolTipText(Label(Row->File + (Row->BlockReason.IsEmpty() ? FString() : TEXT("\n") + Row->BlockReason)))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                    .ContentPadding(FMargin(6.0f, 2.0f))
                    .Visibility(Row->Dirty ? EVisibility::Visible : EVisibility::Collapsed)
                    .OnClicked_Lambda([this, Row] { SaveSinglePackage(Row); return FReply::Handled(); })
                    [
                        SNew(STextBlock)
                        .Text(Label(TEXT("保存")))
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                        .ColorAndOpacity(FStyleColors::Foreground)
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                    .ContentPadding(FMargin(6.0f, 2.0f))
                    .OnClicked_Lambda([this, Row] { SyncAssetToBrowser(Row); return FReply::Handled(); })
                    [
                        SNew(STextBlock)
                        .Text(Label(TEXT("定位")))
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                    .ContentPadding(FMargin(6.0f, 2.0f))
                    .OnClicked_Lambda([Row] {
                        FPlatformApplicationMisc::ClipboardCopy(*Row->Package.ToString());
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock)
                        .Text(Label(TEXT("复制路径")))
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SButton)
                    .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                    .ContentPadding(FMargin(6.0f, 2.0f))
                    .OnClicked_Lambda([Row] {
                        FPlatformApplicationMisc::ClipboardCopy(*Row->Chain);
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock)
                        .Text(Label(TEXT("复制引用链")))
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    ]
                ]
            ]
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

            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(11.0f, 5.0f))
                .OnClicked(this, &SCheck::Refresh)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("Icons.Refresh"))
                        .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                        .ColorAndOpacity(FSlateColor::UseForeground())
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Text(Label(TEXT("重新检查")))
                    ]
                ]
            ]

            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(11.0f, 5.0f))
                .Visibility_Lambda([this] { return DirtyCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                .ToolTipText(Label(TEXT("保存依赖链中的所有未保存资源并在完成后刷新")))
                .OnClicked(this, &SCheck::SaveAllDirty)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
                    [
                        SNew(SImage)
                        .Image(FAppStyle::GetBrush("Icons.Save"))
                        .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                        .ColorAndOpacity(FSlateColor::UseForeground())
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).Text_Lambda([this] {
                            return Label(FString::Printf(TEXT("保存未保存 (%d)"), DirtyCount));
                        })
                    ]
                ]
            ]

            // Quiet Selection Status
            + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8.0f, 0.0f)
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.8f))
                .Text_Lambda([this] {
                    const int32 MoveCnt = CountCheckedMovable();
                    const int32 RedirCnt = CountCheckedRedirectors();
                    if (MoveCnt == 0 && RedirCnt == 0) return FText::GetEmpty();
                    if (MoveCnt > 0 && Target.IsEmpty())
                    {
                        return Label(FString::Printf(TEXT("已勾选 %d 项，请先选择目标变更单"), MoveCnt));
                    }
                    TArray<FString> Parts;
                    if (MoveCnt > 0) Parts.Add(FString::Printf(TEXT("%d 个可移入"), MoveCnt));
                    if (RedirCnt > 0) Parts.Add(FString::Printf(TEXT("%d 个重定向器"), RedirCnt));
                    return Label(TEXT("已勾选 ") + FString::Join(Parts, TEXT(" · ")));
                })
                .ColorAndOpacity_Lambda([this] {
                    if (CountCheckedMovable() > 0 && Target.IsEmpty()) return FStyleColors::Warning;
                    return FSlateColor::UseSubduedForeground();
                })
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            ]

            // Secondary Action: Fix Redirectors (shown when redirectors exist)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "Button")
                .ContentPadding(FMargin(12.0f, 5.0f))
                .Visibility_Lambda([this] { return RedirectCount > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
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
                        return Label(Cnt > 0 ? FString::Printf(TEXT("修复重定向器 (%d)"), Cnt) : TEXT("修复重定向器"));
                    })
                ]
            ]

            // Primary Accent Action (Single System Accent Button)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "PrimaryButton")
                .ContentPadding(FMargin(14.0f, 5.0f))
                .IsEnabled_Lambda([this] { return !Target.IsEmpty() && CountCheckedMovable() > 0; })
                .ToolTipText_Lambda([this] {
                    if (Target.IsEmpty()) return Label(TEXT("请先选择或新建目标变更单"));
                    if (CountCheckedMovable() == 0) return Label(TEXT("请勾选至少一个可添加或移入的文件"));
                    return Label(FString::Printf(TEXT("确认后将勾选文件加入变更单 #%s（不会提交）"), *Target));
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
                        return Label(Cnt > 0 ? FString::Printf(TEXT("添加 / 移入 (%d)"), Cnt) : TEXT("添加 / 移入"));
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

        MenuBuilder.BeginSection("Selection", Label(TEXT("勾选")));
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
                Label(FString::Printf(TEXT("勾选同一变更单 (%s) 的可移入项"), *RowCl)),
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

        MenuBuilder.BeginSection("Asset", Label(TEXT("资源")));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("在内容浏览器中定位")),
            FText::GetEmpty(),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
            FUIAction(FExecuteAction::CreateLambda([this, Row] { SyncAssetToBrowser(Row); })));
        if (Row->Asset.IsValid() && !Row->Redirect)
        {
            MenuBuilder.AddMenuEntry(
                Label(TEXT("打开资源")),
                FText::GetEmpty(),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderOpen"),
                FUIAction(FExecuteAction::CreateLambda([this, Row] { OpenAssetEditor(Row); })));
        }
        if (Row->Dirty)
        {
            MenuBuilder.AddMenuEntry(
                Label(TEXT("保存此资源")),
                FText::GetEmpty(),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Save"),
                FUIAction(FExecuteAction::CreateLambda([this, Row] { SaveSinglePackage(Row); })));
        }
        MenuBuilder.AddMenuEntry(
            Label(TEXT("在资源管理器中显示")),
            FText::GetEmpty(),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderOpen"),
            FUIAction(FExecuteAction::CreateLambda([Row] { FPlatformProcess::ExploreFolder(*Row->File); })));
        MenuBuilder.EndSection();

        MenuBuilder.BeginSection("Copy", Label(TEXT("复制")));
        MenuBuilder.AddMenuEntry(
            Label(TEXT("复制资源路径")),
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
        Row->BlockReason.Reset();
        Row->StatusTone = EStatusTone::Ok;
        Row->SeverityRank = 4;

        const FString Cl = Row->State->GetStringField(TEXT("cl"));
        const FString Op = Row->State->GetStringField(TEXT("op"));
        const FString P4Issue = Row->State->GetStringField(TEXT("issue"));

        TArray<FString> Labels;
        if (Row->Dirty)
        {
            Labels.Add(TEXT("未保存"));
            Row->StatusTone = EStatusTone::Attention;
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 1);
        }
        if (Row->Redirect)
        {
            Labels.Add(TEXT("重定向器"));
            Row->StatusTone = EStatusTone::Attention;
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 2);
        }

        if (!P4Issue.IsEmpty())
        {
            TArray<FString> Parts;
            P4Issue.ParseIntoArray(Parts, TEXT(" · "), true);
            for (const FString& Part : Parts)
            {
                Labels.Add(Part);
                if (Part == TEXT("未入库") || Part == TEXT("未校验摘要"))
                {
                    if (Row->StatusTone != EStatusTone::Error) Row->StatusTone = EStatusTone::Attention;
                    Row->SeverityRank = FMath::Min(Row->SeverityRank, 3);
                }
                else
                {
                    Row->StatusTone = EStatusTone::Error;
                    Row->SeverityRank = 0;
                }
            }
        }

        if (!Cl.IsEmpty() && Cl != Target)
        {
            Labels.Add((Cl == TEXT("default")) ? TEXT("在 Default") : TEXT("其他变更单"));
            if (Row->StatusTone != EStatusTone::Error) Row->StatusTone = EStatusTone::Attention;
            Row->SeverityRank = FMath::Min(Row->SeverityRank, 3);
        }

        Row->CanMove = !Row->Dirty && !Row->Redirect && (Target.IsEmpty() || Cl != Target) && !Op.IsEmpty();
        if (!Row->CanMove && !Row->Redirect) Row->Checked = false;

        if (Labels.IsEmpty())
        {
            Row->Status.Reset();
            Row->HasIssue = false;
            Row->StatusTone = EStatusTone::Ok;
            Row->SeverityRank = 4;
        }
        else
        {
            Row->Status = FString::Join(Labels, TEXT(" · "));
            Row->HasIssue = true;
        }

        if (Row->Redirect)
        {
            Row->BlockReason = TEXT("重定向器请通过底部「修复重定向器」单独处理");
        }
        else if (Row->Dirty)
        {
            Row->BlockReason = TEXT("含未保存改动，请先保存后再移入变更单");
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
            BusyMessage = TEXT("正在创建新变更单并刷新状态…");
        }
        else if (Apply)
        {
            BusyMessage = FString::Printf(TEXT("正在核对并将 %d 个文件加入 #%s…"), Files.Num(), *Target);
        }
        else
        {
            BusyMessage = FString::Printf(TEXT("正在查询 P4 并校验 %d 个文件…"), Files.Num());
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
// SDependencyRow Implementation (Quiet Typography + Minimal Semantic Dot)
// -----------------------------------------------------------------------------
void SDependencyRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
{
    Item = InArgs._Item;
    OwnerPanel = InArgs._OwnerPanel;
    SMultiColumnTableRow<FEntry>::Construct(
        FSuperRowType::FArguments()
        .Style(FAppStyle::Get(), "TableView.AlternatingRow")
        .Padding(FMargin(0.0f, 4.5f)),
        InOwnerTable);
}

TSharedRef<SWidget> SDependencyRow::GenerateWidgetForColumn(const FName& ColumnName)
{
    if (!Item.IsValid()) return SNullWidget::NullWidget;

    if (ColumnName == ColCheck)
    {
        const bool bSelectable = Item->CanMove || Item->Redirect;
        const FString Tip = bSelectable
            ? (Item->Redirect ? TEXT("勾选后可使用「修复重定向器」") : TEXT("勾选后可添加/移入目标变更单"))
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
        const FString DisplayStatus = Item->Status.IsEmpty() ? TEXT("正常") : Item->Status;
        const FSlateColor TextColor = (Item->StatusTone == EStatusTone::Ok)
            ? FSlateColor::UseSubduedForeground()
            : FStyleColors::Foreground;

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(6.0f, 1.0f))
            .ToolTipText(Item->BlockReason.IsEmpty() ? Label(DisplayStatus) : Label(DisplayStatus + TEXT("\n") + Item->BlockReason))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 7.0f, 0.0f)
                [
                    MakeStatusDot(Item->StatusTone)
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(Label(DisplayStatus))
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.8f))
                    .ColorAndOpacity(TextColor)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
            ];
    }

    if (ColumnName == ColAsset)
    {
        TSharedRef<SHorizontalBox> TopLine = SNew(SHorizontalBox);
        TopLine->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
        [
            SNew(STextBlock)
            .Text(Label(Item->AssetName))
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 9.0f))
            .ColorAndOpacity(FStyleColors::ForegroundHover)
            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
        ];
        if (Item->IsRoot)
        {
            TopLine->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 5.0f, 0.0f)
            [
                MakeSubtlePill(TEXT("选中"), TEXT("初始选中的根资源"))
            ];
        }
        if (!Item->AssetClass.IsEmpty())
        {
            TopLine->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
            [
                SNew(STextBlock)
                .Text(Label(Item->AssetClass))
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.0f))
                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            ];
        }

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(8.0f, 1.0f))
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
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.0f))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
            ];
    }

    if (ColumnName == ColP4)
    {
        const FString Action = Item->State.IsValid() ? Item->State->GetStringField(TEXT("action")) : FString();
        const FString Cl = Item->State.IsValid() ? Item->State->GetStringField(TEXT("cl")) : FString();

        FString Summary;
        if (!Cl.IsEmpty())
        {
            const FString ClLabel = (Cl == TEXT("default")) ? TEXT("Default") : (TEXT("#") + Cl);
            Summary = Action.IsEmpty() ? ClLabel : (Action + TEXT(" · ") + ClLabel);
        }
        else if (!Action.IsEmpty())
        {
            Summary = Action;
        }
        else
        {
            Summary = Item->CanMove ? TEXT("未入库") : TEXT("已入库");
        }

        return SNew(SBox)
            .VAlign(VAlign_Center)
            .Padding(FMargin(6.0f, 1.0f))
            [
                SNew(STextBlock)
                .Text(Label(Summary))
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.8f))
                .ColorAndOpacity(!Cl.IsEmpty() ? FStyleColors::Foreground : FSlateColor::UseSubduedForeground())
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
            ];
    }

    if (ColumnName == ColActions)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f, 0.0f)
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
                    .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f, 0.0f)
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
                    .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                    .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(1.0f, 0.0f)
            [
                SNew(SButton)
                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
                .ToolTipText(Label(TEXT("保存未保存资源")))
                .Visibility(Item->Dirty ? EVisibility::Visible : EVisibility::Collapsed)
                .OnClicked_Lambda([WeakPanel = OwnerPanel, Entry = Item] {
                    if (auto Panel = WeakPanel.Pin()) Panel->SaveSinglePackage(Entry);
                    return FReply::Handled();
                })
                [
                    SNew(SImage)
                    .Image(FAppStyle::GetBrush("Icons.Save"))
                    .DesiredSizeOverride(FVector2D(12.0f, 12.0f))
                    .ColorAndOpacity(FSlateColor::UseForeground())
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
                        ? (TEXT(" — ") + FPackageName::GetShortName(Roots[0].ToString()))
                        : FString::Printf(TEXT(" — %d 个资源"), Roots.Num());

                    auto Window = SNew(SWindow)
                        .Title(P4Dependencies::Label(TEXT("P4 依赖检查") + Suffix))
                        .ClientSize(FVector2D(1180.0f, 720.0f))
                        .MinWidth(880.0f)
                        .MinHeight(540.0f)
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

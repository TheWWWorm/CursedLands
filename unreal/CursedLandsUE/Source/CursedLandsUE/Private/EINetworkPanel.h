#pragma once
#include "EIFormats_dropdown.h"
#include "EIStageMaterial.h"
// The Multiplayer screen (ui/network_panel.gd, ui/internet_panel.gd): the frozen,
// greyed frame, 800x600 layout, panels in the saveload frames, Options-style rows,
// the choice of game, a page per choice, addresses, LAN list and internet list.
#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_lmp.h"
#include "EIFormats_camp.h"
#include "EIFormats_training.h"
#include "EITipPaint.h"
#include "EIPadPanel.h"

class UEICoopFrontend;
class UTexture2D;
struct FEIFrozenFrame;

class SEINetworkPanel : public SLeafWidget, public IEIPadPanel
{
	friend class FEIUiDriver;  // the UI state comparison opens the character screens
	friend class FEINetworkListScrollTest;  // PAR-8c65a74
	friend class FEINetworkCharPadTest;
	friend class FEICoopOptionsReturnTest;  // PAR-5054f9c
public:
	// mp_char_panel.gd pad_active / pad_targets / pad_press (AUD-217aef0): on the character list, creation and kit
	// screens every painted target (buttons, rows, faces, the attribute and height steps, voices, the name field, kit
	// cells) is a D-pad snap target that A clicks, and Y is OK / Next. The View camp, a message box and the clan box
	// keep their own keys. Elsewhere the panel's keys stay as they are.
	virtual bool PadActive() const override;
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	virtual bool PadPress(const FString& Action, bool bDown) override;
	SLATE_BEGIN_ARGS(SEINetworkPanel) {}
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	void Setup(UEICoopFrontend* InFrontend);
	void Open(TSharedPtr<FEIFrozenFrame> InFrame);
	void Close();
	bool IsUp() const {return bUp;}
	void ShowPage(ei::netmenu::Page Page);
	bool CharactersOpen() const {return CharMode != 0;}
	virtual void Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime) override;
	// The character screens' figure as last shown (the driver's report).
	int32 CharDollFrames = 0;
	FString CharDollProto;
	float CharTurn = 0.0f;
	void Refresh(UTexture2D* Saveload, UTexture2D* Scrollbar);
	// Test drivers go through the same hit test as the pointer: the centre of a
	// target drawn last ("ok", "cancel", "mode:host_coop", "row:name", ...).
	bool PressTarget(const FString& Id);
	// The same with Shift held (an arrow goes to its list's end), and the left button held from a driver's press
	// until it sets bTestHeld back (an arrow keeps scrolling).
	bool PressTargetShift(const FString& Id);
	// A target's centre in Slate's absolute (desktop) space, as last painted (the menu driver's "hover").
	bool TargetAbsolute(const FString& Id, FVector2D& Out) const;
	bool bTestHeld = false;
	// The character screens' lists: where each shows from and the furthest it can (the driver's report).
	void CharScrollReport(TMap<FString, int32>& Out) const;
	bool HasTarget(const FString& Id) const {return Targets.Contains(Id);}
	void TypeText(const FString& Text);
	void PressKey(FKey Key);
	FString FocusedField() const {return Focus;}
	void FieldReport(TArray<FString>& Out) const;
	int32 PaintCount() const {return Paints;}
	bool InternetOpen() const {return bInternet;}
	void OpenInternet();
	float LongestOverflow() const {return Overflow;}
	// The message over the page: an Autochess session's own (connecting, why a join failed) on its pages (CL-673).
	FString StatusLine() const;

	virtual FVector2D ComputeDesiredSize(float) const override {return FVector2D(800, 600);}
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
	virtual bool SupportsKeyboardFocus() const override {return true;}
	virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
	virtual FReply OnKeyChar(const FGeometry&, const FCharacterEvent&) override;

private:
	struct FRow {FString Id, Kind, Label, Value, Hint;bool bOn = true;};
	TArray<FRow> Rows() const;
	void Activate(const FString& Id, int32 Dir);
	void Primary();
	void GoBack();
	void Press(const FString& Id);
	// A choice with more than three entries opens as a dropdown (EIFormats_dropdown.h).
	bool ChoiceItems(const FString& Id, TArray<FString>& Titles, int32& Index) const;
	bool DropRowOn(const FString& Id) const;
	bool DropShown(const FString& Id) const {TArray<FString> Items;int32 Now = 0;return ChoiceItems(Id, Items, Now) && ei::dropdown::uses(Items.Num());}
	void OpenDrop(const FString& Id);
	void PickDrop(int32 Index);
	FString DropRow;
	mutable int32 DropFirst = 0;
	int32 DropHover = -1;
public:
	FString OpenDropdown() const {return DropRow;}
private:
	FString Hit(const FVector2f& P) const;
	FVector2f To800(const FVector2D& Absolute) const;
	FString& FieldText(const FString& Id);
	void CommitName();
	void ModeFollowHover();
	FString ModeTitle(ei::netmenu::Page P) const;
	FString ModeDesc(ei::netmenu::Page P) const;
	FString ModeOff(ei::netmenu::Page P) const;
	FString PageDesc() const;
	FString OkLabel() const;
	bool OkEnabled() const;
	FString CancelLabel() const;
	TArray<ei::netmenu::Game> LanItems() const;
	// LMP's network characters (ui/mp_char_panel.gd) and online autochess's rows
	// (ui/arena_online_panel.gd): EINetworkChar.inl.
	FString GameIsland(const ei::netmenu::Game& Game) const;
	void OpenCharacters();
	void CloseCharacters();
	void PressCharacter(const FString& Id);
	bool StepCreationPoint(const FString& Id, bool bPress);
	FString HeldCreationTarget;
	float HeldCreationDelay = 0.0f;
	// _open_camp / _close_camp: View's camp screen on a stand-in hero and party
	// state (MpCampHost); its changes are written to the character file on leaving.
	bool OpenViewCamp();
	void CloseViewCamp();
	bool ViewCampOpen() const { return CharMode == 5; }
	TWeakObjectPtr<class AEIUnit> ViewUnit;
	TWeakObjectPtr<class AEIPlayGameState> ViewState;
	int32 ViewSaves = 0;
	void StartCreating(const FString& Prototype);
	void ChangeFace(int32 Group, int32 Index);
	// mp_char_panel.gd _apply_voice(true): the click and the arrow keys choose a voice and it says one of its lines
	// (a Selected acknowledgement, else a Move one); before, the keys changed it silently (AUD-68f66d0).
	void ChooseVoice(int32 Index);
	void EnterKit();
	void FinishKit();
	void PickFirstKit();
	void AskCharacterBox(const TCHAR* TitleKey, const TCHAR* TextKey, bool bOkAlone, TFunction<void(bool)> Answered);
	bool CharBoxUp() const;
	void ScrollCharacters(const FVector2f& At, int32 Step, bool bEdge);
	// MpCharPanel _press / _scroll_list (scroll_repeat.gd, as the camp's lists): an arrow steps its list once,
	// keeps stepping while held, and with Shift goes to the list's end (GitHub #186). "list", "voice", "face0",
	// "face1", and the kit's "known" / "avail".
	void ScrollCharList(const FString& Which, int32 Delta, bool bEdge);
	bool BeginCharScroll(const FString& Id);
	ei::camp::ScrollRepeat CharRepeat;
	FString CharRepeatList;
	// GitHub #243: the face strips glide as the original's (game.exe 0x613e60 builds both from class 0x741bf4,
	// whose update is the camp rows' 0x620a10 and whose draw 0x629ab0 slides the cells), as the camp's bag row.
	ei::camp::RowGlide FaceGlide[2];
	float FaceFrac[2] = {0.0f, 0.0f};
	int32 FaceGlideFrames = 0;
	float FaceGlideMaxFrac = 0.0f;
	void TickFaceGlides(float Dt, bool bHeld);
	void ReleaseFaceGlides();
	bool bClickShift = false;
	int32 CharTipId() const;
	void TickCharScreens(const ei::talk::Frame& F, float Dt);
	void ReleaseCharScreens();
	void PressChess(const FString& Id, int32 Dir);
	FString CharacterTitle() const;
	class UEILmpSubsystem* Lmp() const;
	class UEIArenaOnline* Chess() const;
	bool ChessActive() const;

	TWeakObjectPtr<UEICoopFrontend> Frontend;
	TSharedPtr<FEIFrozenFrame> Frame;
	FSlateBrush GreyBrush, SaveloadBrush, ScrollbarBrush;
	// MpCharPanel's sheets, its signpost board and the Multiplayer page's.
	FSlateBrush CampMBrush[4], CampInfoBrush, InventoryBrush, SlotsBrush, BoardBrush;
	FSlateBrush RuneMarksBrush;
	TStrongObjectPtr<UTexture2D> RuneMarksTexture;
	TStrongObjectPtr<UTexture2D> CampMTexture[4], CampInfoTexture, InventoryTexture, SlotsTexture;
	FEIStageMaterial BoardMaterial{nullptr, &BoardBrush};  // CL-309: let go with its world
	void LoadCharSheets();
	bool bUp = false, bInternet = false, bDrag = false;
	FString Hover, Focus, BookSelected, Tip;
	int32 Selected = -1, BookTop = 0, SortColumn = 0, InternetSelected = -1, InternetTop = 0;
	// PAR-8c65a74: each list's items and place as last drawn, so a wheel or an arrow clamps to them, only over the list.
	mutable int32 BookCount = 0, InternetCount = 0;
	mutable FVector4f BookRect = FVector4f(0, 0, 0, 0), InternetRect = FVector4f(0, 0, 0, 0);
	bool bSortDescending = false, bNameEdited = false;
	int32 CharMode = 0;  // 0 the page, 1 the selection, 2 creation, 3 equipment and skills, 4 View (skills only), 5 View on the camp screen
	int32 CharSelected = -1, FaceIndex = 0, VoiceIndex = 0, WeaponIndex = 0, BeltIndex = 0, SpellIndex = 0;
	static constexpr int32 CharRows = 10, CharCells = 7, CharVoiceRows = 11;
	int32 CharTop = 0, VoiceTop = 0, FaceTop[2] = {0, 0}, KnownScroll = 0, AvailScroll = 0, CharTurnDir = 0;
	TArray<FString> CharFacesBy[2];
	// A face cell: a hidden figure's portrait, as the camp's faces (Portrait.show_proto).
	TMap<FString, TWeakObjectPtr<class AEIUnit>> FaceUnits;
	// Seven cells of each strip and the eighth coming in while it glides.
	static constexpr int32 FaceSlots = CharCells + 1;
	FSlateBrush FaceBrushes[FaceSlots * 2];
	FEIStageMaterial FaceMaterials[FaceSlots * 2];  // bound to FaceBrushes in Construct
	// Equipment and skills.
	struct FKitView {FString Kind, Item;FVector4f Cell = FVector4f(0, 0, 0, 0);FSlateBrush Brush;ei::hud::Rect Pixels;bool bDim = false;};
	TArray<FKitView> KitViews;
	TMap<int32, TStrongObjectPtr<UTexture2D>> SpellPictures;
	TArray<FEIStageMaterial> KitMaterials;
	TMap<FString, ei::hud::ItemSpin> KitSpins;
	ei::lmp::Character KitCopy;
	FString PickWeapon, PickBelt, PickSpell, ViewFile;
	ei::camp::SkillsView KitSkills;
	TArray<FString> KitLabels;
	std::vector<ei::camp::HeroRow> KitRows;
	TUniquePtr<ei::training::Perks> KitPerks;
	TSharedPtr<class SEIMessageBox> CharBox;
	mutable EITip::FState CharTip;
	FVector2f CharPointer = FVector2f(-1.0f, -1.0f);
	bool bFemale = false, bEditClan = false;
	TArray<FString> CharFaces;
	TArray<FString> CharVoices;
	FString PreviewedVoice;  // the voice whose line ChooseVoice last played (AUD-68f66d0 report field)
	FString CharName, CharClan;
	std::vector<std::string> KitWeapons, KitBelt, KitSpells;
	ei::lmp::Character Draft;
	// mp_char_panel.gd's figure: a hidden unit's look through the camp's doll.
	void TickCharFigure(float K);
	void ReleaseCharFigure();
	TWeakObjectPtr<class AEIUnit> CharFigure;
	FEIStageMaterial CharDoll{nullptr, &CharDollBrush};
	FSlateBrush CharDollBrush;
	FString CharFigureKey;
	double CaretStart = 0;
	mutable TMap<FString, FVector4f> Targets;
	mutable TArray<FString> TargetOrder;
	mutable FVector2f CachedAbs = FVector2f::ZeroVector;
	mutable FVector2f CachedSize = FVector2f(800, 600);
	mutable FGeometry PadGeometry;  // the last paint's geometry in desktop space (IEIPadPanel::DesktopGeometry)
	mutable int32 Paints = 0;
	// The character screens' help as last painted, "title|text" (the menu driver's fields; GitHub #157).
	mutable FString ShownHelp;
	mutable float Overflow = 0;
	mutable float CachedScale = 1;
};

// The session's overlay: chat lines, the chat input, player names, the players
// screen (ui/chat_overlay.gd, ChatLine, ui/player_names.gd, ui/players_panel.gd).
class SEICoopOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEICoopOverlay) {}
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	void Setup(UEICoopFrontend* InFrontend);
	void AddChat(int32 Seat, const FString& Name, const FString& Text);
	void AddNotice(const FString& Text);
	void Clear();
	void OpenChat();
	void CloseChat();
	bool ChatOpen() const {return bChat;}
	void OpenPlayers();
	void ClosePlayers();
	bool PlayersOpen() const {return bPlayers;}
	void TypeText(const FString& Text);
	// ChatLine's editing keys (the original 0x5e3230): Left, Right, Home, End, Backspace and Delete at the caret.
	bool EditKey(const FKey& Key);
	FString TypedLine() const {return Line;}
	int32 CaretAt() const {return Caret;}
	void Submit();
	bool PressTarget(const FString& Id);
	int32 Lines() const {return int32(Log.lines().size());}
	FString LastLine() const {return LastText;}
	FString Row(int32 I) const {return Log.lines().size() > size_t(I) && I >= 0 ? FString(UTF8_TO_TCHAR(Log.lines()[size_t(I)].text.c_str())) : FString();}
	// The view the rows wrap for (ei::netmenu::chatWrapWidth); paint keeps it current.
	void FitTo(const FVector2D& View) const {WrapWidth = ei::netmenu::chatWrapWidth(float(View.X), float(View.Y));}
	float RowWidth() const {return WrapWidth;}
	// A row's width as the rows are wrapped (frame units at the chat font).
	static float MeasureRow(const FString& Text);
	int32 NamesDrawn() const {return Names;}
	int32 LinesDrawn() const {return Drawn;}  // chat and notice lines on the last frame
	// The journal hides the lines and holds their clock: they come back when it closes (GitHub #191).
	bool Covered() const;
	void Refresh();
	bool PlayersPlateAt(const FVector2D& Absolute) const;
	// The drawn plate's centre in absolute pixels, zero before it is drawn (the CL-221 probe).
	FVector2D PlayersPlateCenter() const
	{
		return ListBox.Z > 0 ? FVector2D(CachedAbs.X + ListBox.X + ListBox.Z * 0.5f, CachedAbs.Y + ListBox.Y + ListBox.W * 0.5f) : FVector2D::ZeroVector;
	}
	// players_panel.gd _on_kick / _on_ban: the confirmation box before a removal.
	bool ConfirmUp() const;
	bool AnswerConfirm(bool bYes);
	FString ConfirmText() const {return ConfirmMessage;}

	virtual FVector2D ComputeDesiredSize(float) const override {return FVector2D(800, 600);}
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
	virtual bool SupportsKeyboardFocus() const override {return bChat || bPlayers;}
	virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
	virtual FReply OnKeyChar(const FGeometry&, const FCharacterEvent&) override;
	virtual void Tick(const FGeometry&, const double, const float) override;
	// The chat line closes when the game takes the keys (a click, a move): Enter could not reach it again and the
	// open line held every other screen (GitHub #195).
	virtual void OnFocusLost(const FFocusEvent& Event) override;

private:
	void Press(const FString& Id);
	void AskRemoval(int64 Who, bool bBan);
	void UpdateVisibility();
	int64 Clock() const;  // the lines' clock, held while Covered
	int64 HeldMs = 0, HeldAt = -1;
	mutable float WrapWidth = 780.0f;
	std::vector<std::string> Wrap(const FString& Text) const;
	TWeakObjectPtr<UEICoopFrontend> Frontend;
	TSharedPtr<class SEIMessageBox> Confirm;
	FString ConfirmMessage;
	ei::netmenu::ChatLog Log;
	FString Line, LastText, Pending;
	int32 Caret = 0;  // where TypeText inserts, 0 to Line.Len()
	bool bChat = false, bPlayers = false;
	FSlateBrush SaveloadBrush;
	mutable TMap<FString, FVector4f> Targets;
	mutable FVector2f CachedAbs = FVector2f::ZeroVector;
	mutable float CachedK = 1, CachedX = 0, CachedY = 0;
	mutable int32 Names = 0, Drawn = 0;
	mutable FVector4f ListBox = FVector4f(0, 0, 0, 0);
};

#pragma once
#include "EIPadPanel.h"
#include "EIStageMaterial.h"

#include "CoreMinimal.h"
#include "EIFormats_hud.h"
#include "EITipPaint.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

class SEIMessageBox;
class UTexture2D;
class UEISaveGame;
class UWorld;

// What the Load screen lists about a save (game/save_info.gd SaveInfo): the
// original's info.sav next to each save (ei::saves::Info) and its 256 x 192
// shot. Remake layout: <Saved>/SaveGames/<slot>.sav (the UEISaveGame), beside
// it <slot>.info.sav in the original's format and <slot>.shot.png.
struct FEISaveEntry
{
	FString Slot, Name, Allod, Zone;
	float GameHours = 0.0f;
	int64 Time = 0;      // unix seconds of the save
	bool bError = false; // no readable info (the original's "Error Save")
	bool bFresh = false; // the Save screen's first row, not on disk yet
};

// The frame as the game switched to its menus (GameHUD._esc_frame): its
// pixels (the Save screen's new shot) and a greyed copy (Interface800.dim_layer:
// dot(rgb, (0.125, 0.25, 0.0625))) drawn behind the menus.
struct FEIFrozenFrame
{
	TArray<FColor> Pixels;
	int32 W = 0, H = 0;
	TStrongObjectPtr<UTexture2D> Grey;
	TStrongObjectPtr<UTexture2D> Shot;  // ei::saves::shotSize: up to 1024 x 768
	// The shot's pixels, resized once by Prepare on a worker (LDP-783ef41: a manual save resized the frame again on
	// the game thread for its picture).
	TArray<FColor> ShotPixels;
	int32 ShotW = 0, ShotH = 0;
	// The next rendered viewport or window with Slate. Done also runs if the
	// originating viewport is gone or no pixels are available.
	static void Request(const TSharedPtr<FEIFrozenFrame>& Frame, TFunction<void()> Done = nullptr, bool bWithUI = false);
	// Modal backdrop only. The capture includes Slate and does not wait for the GPU.
	static void RequestModal(const TSharedPtr<FEIFrozenFrame>& Frame, TFunction<void()> Done);
	// The one present hook modal captures share, bound at engine start (never per capture: render-thread race).
	static FDelegateHandle PresentHookHandle;
	void Fill(int32 InW, int32 InH, const TArray<FColor>& Colors);
	// Fill in two halves (CL-184): Prepare's per-pixel grey and shot resize run on any thread, Apply's textures on the
	// game thread.
	struct FPrepared
	{
		TArray<FColor> Pixels, Grey, Small;
		int32 W = 0, H = 0, SmallW = 0, SmallH = 0;
	};
	static FPrepared Prepare(int32 InW, int32 InH, TArray<FColor> Colors);
	void Apply(FPrepared&& P);
	// Scene reads that waited on the GPU on the game thread (the -EIFrozenSync path); the default path makes none.
	static int32 BlockingReads();
	bool IsValid() const { return W > 0 && H > 0 && Pixels.Num() == W * H; }
	// The save picture (ShotPixels, the frame at shotSize), as PNG bytes.
	bool ShotPng(TArray64<uint8>& Out) const;
};

class USaveGame;
namespace EISaves
{
	// Logical slot names stay quick/autosave/saveN. Only the storage path
	// differs for LiA; the historical base campaign paths remain unchanged.
bool SelectCampaign(const FString& Id);
FString CampaignId();
FString StorageSlot(const FString& LogicalSlot);
FString Directory();
FString SlotPath(const FString& Slot, const TCHAR* Ext = TEXT("sav"));
// Every save with its info, newest first (SaveInfo.list).
TArray<FEISaveEntry> List();
FEISaveEntry Read(const FString& Slot);
// The slot's world (the UEISaveGame) through EIAtomicFile: a failed write keeps the previous save.
bool WriteSave(const FString& Slot, USaveGame* Save);
// Session.load_game's check before the world changes: the slot decodes to a current-version
// UEISaveGame for the active campaign that names its map.
bool Readable(const FString& Slot, FString* Error = nullptr, bool bKeyed = false);
// The slot's world as UGameplayStatics::LoadGameFromSlot decodes it, only when the file starts with the engine's save tag
// ("GVAS"): without it the engine takes a file as a very old save and reads a class name from whatever bytes follow, so a
// damaged or foreign file asserted (a crash) instead of being refused. Null when refused or not decoded.
class UEISaveGame* LoadWorld(const FString& Slot);
// Waits (up to TimeoutSeconds) for the save pictures the thread pool is still writing (WriteShotLater). False on a
// timeout.
bool WaitForPreviewWrites(double TimeoutSeconds = 10.0);
// The slot's save as Readable last decoded it (unchanged since: the same file size and time), handed over once;
// otherwise decoded now. StartPlay's load takes it so a load decodes the file once (load audit LDP).
UEISaveGame* TakeDecoded(const FString& Slot);
bool WriteInfo(const FString& Slot, float GameHours, const FString& Allod, const FString& Zone, const FString& Name);
// The slot's world encoded and written, with its info, by the thread pool, each such write after the one before; Done runs on the game thread with whether both were written (CL-222: a co-op merge's 30 MB save was
// written and flushed on the game thread at every progress package).
void WriteSaveLater(const FString& Slot, USaveGame* Save, float GameHours, const FString& Allod, const FString& Zone,
	const FString& Name, TFunction<void(bool)> Done);
// Waits (up to TimeoutSeconds) for the WriteSaveLater writes still running. False on a timeout.
bool WaitForSaveWrites(double TimeoutSeconds = 10.0);
bool WriteShot(const FString& Slot, const FEIFrozenFrame& Frame);
// SaveInfo.write_shot: the next frame of the game view as the slot's shot.
void WriteShotLater(const FString& Slot, const UWorld* World);
// Removes a slot's sidecar ("info.sav", "shot.png") so a new world never shows an older generation's
// name, time or picture when its own sidecar could not be written. True when none is left; one that
// cannot be removed is marked "<file>.stale", and Read / LoadShot / Rename skip it until a new write.
bool DropSidecar(const FString& Slot, const TCHAR* Ext);
UTexture2D* LoadShot(const FString& Slot);
// AUD-a7a7d6c: the world file first; its info and shot go only once it is gone, so a save that cannot be deleted
// (locked, protected) keeps its name and picture. False when the world file is left.
bool Delete(const FString& Slot);
bool DeleteSavedFiles(const FString& WorldFile);
// The bulk delete: every slot in turn; the ones left go to Failed. Returns the number deleted.
int32 DeleteSlots(const TArray<FString>& Slots, TArray<FString>& Failed);
// SaveInfo.rename_to: the info.sav's name replaced (the world, shot and date
// kept), written beside it and moved over; false when refused or not written.
bool Rename(const FString& Slot, const FString& Name);
// LoadPanel._zone_picture (remake): a save without a shot shows its zone's
// minimap picture (map.txt "#minimap"), north at the top; cached by name.
UTexture2D* ZonePicture(const UObject* Context, const FString& Zone);
// new_slot: "save" + one more than the largest number after "save".
FString NewSlot();
// The newer of the quick save and the zone autosave ("" if neither).
FString Latest();
// The row's texts: default_name / display_name, date_text, allod_text, zone_text, day_text.
FString DisplayName(const UObject* Context, const FEISaveEntry& E);
FString DateText(const FEISaveEntry& E);
FString AllodText(const UObject* Context, const FEISaveEntry& E);
FString ZoneText(const UObject* Context, const FEISaveEntry& E);
FString DayText(const UObject* Context, const FEISaveEntry& E);
// The free space check (LoadPanel._disk_ok): the drive's free bytes against
// 1 000 000 + Needed; true when the drive cannot be asked. Needed is asked only when the room is below
// 1 000 000 + RoomyBytes (LDP-260985c: the estimate builds and serialises the whole save, and the write builds it again).
constexpr uint64 RoomyBytes = 512ull * 1024 * 1024;  // far beyond any save (the largest seen: about 46 MB)
bool DiskRoom(uint64 Free, TFunctionRef<int64()> Needed);
bool DiskOk(TFunctionRef<int64()> Needed);
}

// The original's Load / Save screen (ui/load_panel.gd LoadPanel) over the
// frozen, greyed frame, in the 800 x 600 frame fitted to the window: the list
// (16 rows, the name and date; the selection bar; the scroll bar), the
// preview, the info (allod, zone, "Day N, h:mm", the slot), the check,
// Delete and cross sprites with their tips; the escMenu signpost's "load" or
// "save" board below (AEIPortraits::Board), sliding in over 0.5 s when opened
// from the Esc menu (the texts appear when it ends). Save mode: the first row
// is the save about to be made, selected; the selected row's name is edited
// (the first key clears it; the caret; 60 characters under 178 points; quick
// and auto saves keep theirs). Check / Enter / double click loads, or saves
// (another row asks "overwrite" first); Delete asks "delete"; Esc / cross
// closes. Up / Down, PgUp / PgDn, the wheel over the list and the scroll bar.
class SEISaveLoad : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEISaveLoad) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void Setup(UWorld* InWorld, UTexture2D* Saveload, UTexture2D* Scrollbar, TSharedPtr<SEIMessageBox> InBox);
	// LoadPanel.open: Load (bSave false) or Save with the new entry Fresh; the
	// frame behind; bSlide: opened from the Esc menu.
	void Open(bool bSave, TSharedPtr<FEIFrozenFrame> InFrame, bool bSlide, const FEISaveEntry* Fresh = nullptr);
	void Close(bool bLoading = false);
	bool IsUp() const { return bUp; }
	bool IsSaveMode() const { return bSaveMode; }
	// SaveTransfer.imported: the list again, with the new slots.
	void Reload() { Refresh(nullptr); }

	TFunction<bool(const FString& Slot)> OnLoad;
	// The slot, the name and the frame behind the screen (the new shot).
	TFunction<bool(const FString& Slot, const FString& Name, const FEIFrozenFrame* Frame)> OnSave;
	TFunction<void(bool bLoading)> OnClosed;
	// The bytes a save would write (Session.save_bytes_needed); 0 = no check.
	TFunction<int64()> BytesNeeded;

	// The list, the selection and the edit (smoke checks and the input below).
	TArray<FEISaveEntry> Saves;
	int32 Sel = -1, Top = 0;
	// Remake: several rows (Ctrl / Shift) and F2's renaming of the selected save.
	ei::saves::Selection Selection;
	bool bRenaming = false;
	int32 Renames = 0, RenameFailures = 0, ZonePictures = 0, DeleteFailures = 0, UnreadableRows = 0;
	FString LastDeleteMessage;
	bool Single() const { return ei::saves::single(Selection); }
	void BeginRename();
	void CancelRename();
	void CommitRename();
	FString Edit;
	bool bEdited = false;
	int32 Caret = 0;
	float Slide = 1.0f;
	int32 Opens = 0, Loads = 0, SavesMade = 0, Deletes = 0, Boxes = 0;
	void Select(int32 Index, bool bExtend = false, bool bToggle = false);
	// _accept / _delete / _cancel, as their buttons.
	void Accept();
	void DeleteSelected();
	void Cancel();
	// A typed character / an editing key on the selected row (_unhandled_key_input).
	void TypeChar(TCHAR C);
	void EditKey(const FKey& Key);
	// The control's centre in 800 x 600 points (smoke runs click it there).
	static FVector2f RowCentre(int32 Row);
	// A click at an 800-space point (bDouble: a double click; Shift / Ctrl held), as the mouse.
	void ClickAt(const FVector2f& P, bool bDouble, bool bShift = false, bool bCtrl = false);
	// The pointer at an 800-space point (its tips), as a mouse move.
	// Slate's synthetic moves (the real cursor, no motion) leave it; a real mouse move takes over.
	void PointAt(const FVector2f& P)
	{
		Pointer = P;
		bPinned = true;
	}

	virtual void Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	virtual FReply OnKeyChar(const FGeometry& G, const FCharacterEvent& E) override;

private:
	TWeakObjectPtr<UWorld> World;
	TSharedPtr<SEIMessageBox> Box;
	TSharedPtr<FEIFrozenFrame> Frame;
	FSlateBrush SaveloadBrush, ScrollBrush, GreyBrush, ShotBrush, BoardBrush;
	bool bSaveload = false, bScroll = false;
	bool bUp = false, bSaveMode = false, bHideText = false;
	TStrongObjectPtr<UTexture2D> ShotTexture;
	FEIStageMaterial BoardMaterial{nullptr, &BoardBrush};  // CL-309: let go with its world
	bool bDrag = false;
	float Grab = 0.0f, Acc = 0.0f;
	int32 Hold = 0;
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	bool bPinned = false;  // PointAt's pointer (smoke runs)
	mutable EITip::FState Tip;  // the buttons' tips (TipLayer)
	bool Editable() const;
	void FirstEdit();
	void Refresh(const FEISaveEntry* Fresh);
	void LoadSelected();
	void SaveSelected();
	void Sound(const TCHAR* Path) const;
	FVector2f ToPoints(const FGeometry& G, const FVector2f& Local) const;
};

// The in-game Esc menu (ui/esc_signpost.gd EscSignpost, GameHUD._open_menu):
// the frozen, greyed frame and the carved signpost (unmoco1, escmenu00 /
// escmenu00labels) at (400, 700), depth 4.8, opening with uspecial02 on its
// last frame (shift.wav); a hovered board turns (its uspecial, stone.wav),
// off them cidle; a click plays ok.wav and acts: Save, Load, Return, Exit
// (asks "quit" first), Options (not ported). Esc returns (ok.wav).
class SEIEscMenu : public SLeafWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEIEscMenu) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void Setup(UWorld* InWorld, const std::vector<std::array<float, 4>>& InRects);
	void Open(TSharedPtr<FEIFrozenFrame> InFrame);
	void Close();
	bool IsUp() const { return bUp; }
	// Hidden under a screen it opened (the signpost keeps its place).
	void SetCovered(bool bCovered);
	bool IsCovered() const { return bCovered; }
	TFunction<void(const FString& Action)> OnAction;
	// A board whose action the game refuses (an original multiplayer game has no saving and no campaign load,
	// issue 142): it does not turn under the pointer, and a press plays the screens' close sound and does nothing.
	TFunction<bool(const FString& Action)> Locked;
	bool IsLocked(int32 Board) const;
	int32 LockedPresses = 0;
	int32 Hover = -1, Opens = 0, Clicks = 0;
	// PlayersPanel.EscButton (remake): the co-op host's "Players" plate at
	// 575,410 110 x 22, lit under the pointer; a press asks for "players".
	static constexpr float PlayersRect[4] = {575.0f, 410.0f, 110.0f, 22.0f};
	bool bPlayersButton = false, bPlayersHover = false;
	int32 PlayersPresses = 0;
	bool PlayersAt(const FVector2f& P800) const;
	void PressPlayers();
	// EscSignpost.pad_press on every seat (CL-360): Y (pause) pressed is a quick save, X (context) held a quick load,
	// sent as the boards' OnAction (each seat's Esc flow). True when the press was one.
	bool PadPress(const FString& Action, bool bDown, bool bHold);
	using IEIPadPanel::PadPress;  // the panel's two-argument press stays visible (clang -Woverloaded-virtual)
	FString HoverClip;
	// A board pressed (the click, or a smoke run).
	void Press(int32 Board);
	int32 BoardAt(const FVector2f& P800) const;
	const std::vector<std::array<float, 4>>& BoardRects() const { return Rects; }
	// The pointer at an 800-space point (the mouse moves, smoke runs).
	void HoverAt(const FVector2f& P800) { SetHover(BoardAt(P800)); }
	// The pad (EscSignpost.pad_targets): the boards as snap targets, under a screen it opened none.
	virtual bool PadActive() const override { return bUp && !bCovered; }
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	mutable FGeometry PaintGeometry;

	virtual void Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;

private:
	TWeakObjectPtr<UWorld> World;
	TSharedPtr<FEIFrozenFrame> Frame;
	std::vector<std::array<float, 4>> Rects;
	FSlateBrush GreyBrush, BoardBrush, PlayersBrush;
	// The Players plate's sheet, made at its first paint: the brush alone does not keep it from collection.
	mutable TStrongObjectPtr<UTexture2D> PlayersSheet;
	FEIStageMaterial BoardMaterial{nullptr, &BoardBrush};  // CL-309: let go with its world
	bool bUp = false, bCovered = false, bOpening = false;
	// CL-528: a cover asked for before the menu is up (Options opened straight over a menu still waiting for its
	// frozen frame); Open keeps it, so the late menu neither shows over Options nor takes its keys and the pad.
	bool bCoverOnOpen = false;
	void SetHover(int32 Board);
};

// Shared by the play and menu modes: a texture of the original's sheets
// ("saveload", "Scrollbar"), unflipped, kept by the caller.
UTexture2D* EIInterfaceTexture(const UObject* Context, const char* Name);

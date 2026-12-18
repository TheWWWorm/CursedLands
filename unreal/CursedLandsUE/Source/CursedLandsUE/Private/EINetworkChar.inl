// Menu-only character authoring owns its editable preview. Live clients use records.
namespace
{
AEIUnit* SpawnCharacterPreview(UWorld* World, const FEISavedUnit& R)
{
	FEIUnitSpawn Spawn;
	Spawn.Prototype = R.Prototype;
	Spawn.Name = R.MobName;
	Spawn.Template = R.LookTemplate;
	Spawn.Texture = R.LookTexture;
	Spawn.Parts = R.LookParts;
	Spawn.Complexion = R.LookComplexion;
	Spawn.bHasArmors = Spawn.bHasWeapons = true;
	Spawn.Armors = R.Armors;
	Spawn.Weapons = R.Weapons;
	Spawn.QuickItems = R.QuickItems;
	Spawn.Side = 0;
	// Far below the map: the record's figure, never a body in the world.
	Spawn.Location = FVector(0.0f, 0.0f, -2000000.0f);
	bool bFailed = false;
	AEIUnit* U = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true, &bFailed);
	if (!U || bFailed)
	{
		if (U) U->Destroy();
		UE_LOG(LogTemp, Warning, TEXT("Session guest record has no figure: %s"), *R.Prototype);
		return nullptr;
	}
	// A locally editable menu preview; never a network-owned character.
	if (AController* C = U->GetController())
	{
		C->UnPossess();
		C->Destroy();
	}
	U->SetActorHiddenInGame(true);
	U->SetActorEnableCollision(false);
	U->SetActorTickEnabled(false);
	if (auto* Move = U->GetCharacterMovement()) {Move->SetMovementMode(MOVE_None);Move->SetComponentTickEnabled(false);}
	return U;
}
void DestroyCharacterPreview(AEIUnit* Unit)
{
	if (Unit) Unit->Destroy();
}
}

// The Multiplayer screen's network characters and online autochess rows, inside
// EINetworkPanel.cpp (ui/mp_char_panel.gd, ui/arena_online_panel.gd).
UEILmpSubsystem* SEINetworkPanel::Lmp() const
{
	const auto* Fe = Frontend.Get();
	return Fe ? Fe->GetGameInstance()->GetSubsystem<UEILmpSubsystem>() : nullptr;
}
UEIArenaOnline* SEINetworkPanel::Chess() const
{
	const auto* Fe = Frontend.Get();
	return Fe ? Fe->GetGameInstance()->GetSubsystem<UEIArenaOnline>() : nullptr;
}
bool SEINetworkPanel::ChessActive() const
{
	const auto* C = Chess();
	return C && C->Active();
}
FString SEINetworkPanel::GameIsland(const ei::netmenu::Game& Game) const
{
	// NetworkPanel._island: a multiplayer game's base, else its mode.
	if (Game.mode == "lmp")
	{
		const auto* L = Lmp();
		return L && !Game.base.empty() ? L->BaseTitle(UTF8_TO_TCHAR(Game.base.c_str())) : FString(TEXT("-"));
	}
	return EIText::T(Game.mode == "autochess" ? TEXT("Autochess") : TEXT("Co-op campaign"));
}
FString SEINetworkPanel::CharacterTitle() const
{
	const auto* L = Lmp();
	ei::lmp::Character C;
	return L && L->SelectedCharacter(C) ? L->Title(C) : EIText::T(TEXT("Choose or create…"));
}
void SEINetworkPanel::OpenCharacters()
{
	auto* L = Lmp();
	if (!L) return;
	FString Why;
	if (!L->UseCharacterData(true, &Why))
	{
		if (auto* Fe = Frontend.Get()) Fe->Status = Why;
		return;
	}
	CharMode = 1;
	Register();  // the character screens take the pad, above panels shown before them (AUD-217aef0)
	Focus.Reset();
	bEditClan = false;
	// _reload: the chosen character, else the first.
	const FString Chosen = L->SelectedFile();
	const auto Files = L->Characters();
	CharSelected = Files.IsEmpty() ? -1 : 0;
	for (int32 I = 0; I < Files.Num(); ++I) if (Files[I].File == Chosen) CharSelected = I;
	CharTop = FMath::Clamp(CharTop, FMath::Max(0, CharSelected - CharRows + 1), FMath::Max(0, Files.Num() - CharRows));
	CharFacesBy[0] = L->Faces(false);
	CharFacesBy[1] = L->Faces(true);
	LoadCharSheets();
}
void SEINetworkPanel::LoadCharSheets()
{
	const auto* Fe = Frontend.Get();
	const UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	if (!World || CampInfoTexture.IsValid()) return;
	const auto Load = [World](const char* Name, FSlateBrush& Brush, TStrongObjectPtr<UTexture2D>& Keep)
	{
		Keep.Reset(EIInterfaceTexture(World, Name));
		Brush.SetResourceObject(Keep.Get());
	};
	Load("campm1", CampMBrush[0], CampMTexture[0]);
	Load("campm2", CampMBrush[1], CampMTexture[1]);
	Load("campm3", CampMBrush[2], CampMTexture[2]);
	Load("campm4", CampMBrush[3], CampMTexture[3]);
	Load("campinfo", CampInfoBrush, CampInfoTexture);
	Load("inventorym01", InventoryBrush, InventoryTexture);
	Load("campslots", SlotsBrush, SlotsTexture);
	Load("modifiers2", RuneMarksBrush, RuneMarksTexture);
}
void SEINetworkPanel::Tick(const FGeometry& G, const double, const float DeltaTime)
{
	const FVector2f Size = FVector2f(G.GetLocalSize()) * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	if (bUp && CharMode != 0) TickCharFigure(F.k);
	else if (CharFigure.IsValid() || CharDoll.IsValid()) ReleaseCharFigure();
	TickCharScreens(F, FMath::Min(DeltaTime, 0.1f));
}
void SEINetworkPanel::TickCharScreens(const ei::talk::Frame& F, float Dt)
{
	const auto* Fe = Frontend.Get();
	UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	AEIPortraits* Stage = World && bUp ? AEIPortraits::Get(World) : nullptr;
	// The arrows turn the figure at 2 rad/s while held.
	CharTurn += float(CharTurnDir) * 2.0f * Dt;
	// A held list arrow scrolls again (scroll_repeat.gd); Shift held meanwhile goes to the end.
	if (CharRepeat.active())
	{
		const bool bApp = FSlateApplication::IsInitialized();
		const bool bHeld = bTestHeld || (bApp && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton));
		if (!bUp || CharMode == 0 || CharBoxUp() || !bHeld) CharRepeat.stop();
		else if (const int32 Steps = CharRepeat.advance(Dt)) ScrollCharList(CharRepeatList, Steps, bApp && FSlateApplication::Get().GetModifierKeys().IsShiftDown());
	}
	TickFaceGlides(Dt, bTestHeld || (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton)));
	if (!HeldCreationTarget.IsEmpty())
	{
		const bool bHeld = bTestHeld || (FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().IsActive() && HasKeyboardFocus()
			&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton));
		if (!bUp || (CharMode != 2 && CharMode != 3) || CharBoxUp() || !bHeld)
		{
			HeldCreationTarget.Reset();
		}
		else if ((HeldCreationDelay -= Dt) <= 0.0f)
		{
			if (StepCreationPoint(HeldCreationTarget, false)) HeldCreationDelay = 0.10f;
			else HeldCreationTarget.Reset();
		}
	}
	// InterfaceBoard over the dimmed screen: the signpost's Multiplayer board, on the
	// selection and on the Multiplayer page (not in a campaign-only game).
	const bool bBoard = Stage && !bInternet && !CharBoxUp() && (CharMode == 1 || (CharMode == 0 && Fe->Page == ei::netmenu::Page::Modes && !Fe->bChessOnly && !Fe->CampaignOnly()));
	UMaterialInstanceDynamic* Board = bBoard ? Stage->Board(TEXT("multiplayer"), TEXT("unmoco2"), TEXT("mainmenu00"), TEXT("mainmenu00labels"),
		{TEXT("but03"), TEXT("button03_multiplayer")}, PI * 0.5f * 1.2f, FVector(400.0, 350.0, 8.0), F.k) : nullptr;
	BoardMaterial.Reset(Board);
	BoardBrush.SetResourceObject(Board);
	if (!Stage || CharMode < 2)
	{
		ReleaseCharScreens();
		return;
	}
	auto* L = Lmp();
	auto* Data = UEIGameDataSubsystem::Get(World);
	if (!L || !Data || !Data->IsOpen() || !Data->Game().db) return;
	if (CharMode == 2)
	{
		// The face cells: seven of each strip.
		TSet<const AEIUnit*> Shown;
		for (int32 Group = 0; Group < 2; ++Group)
		{
			for (int32 I = 0; I < FaceSlots; ++I)
			{
				const int32 Cell = Group * FaceSlots + I;
				const int32 K = FaceTop[Group] + I;
				FaceBrushes[Cell].SetResourceObject(nullptr);
				FaceMaterials[Cell].Reset();
				// The eighth face only while the strip stands between cells.
				if (I == CharCells && FaceFrac[Group] <= 0.0f) continue;
				if (!CharFacesBy[Group].IsValidIndex(K)) continue;
				const FString& Proto = CharFacesBy[Group][K];
				AEIUnit* U = FaceUnits.FindRef(Proto).Get();
				if (!U)
				{
					ei::lmp::Character C;
					FEISavedUnit R;
					FString Error;
					if (!L->NewCharacter(Proto, C) || !L->MakeRecord(C, R, Error)) continue;
					U = SpawnCharacterPreview(World, R);
					if (!U) continue;
					GetDefault<AEIPlayGameMode>()->ApplyRecord(U, R);
					FaceUnits.Add(Proto, U);
				}
				Shown.Add(U);
				const ei::hud::Rect Rect{50.0f + float(I) * 100.0f + 15.0f, (Group == 0 ? 0.0f : 500.0f) + 15.0f, 70.0f, 70.0f};
				// Portrait.show_proto: the head in a 96 x 96 view, here in the 70 x 70 cell at its own height.
				const auto View = EIUnitView::ReadNative(*U, {uint64(U->GetUniqueID()), 1, 1, -1}, {ei::unitview::NameKind::Literal, TCHAR_TO_UTF8(*U->DisplayName)}, true);
				if (UMaterialInstanceDynamic* M = Stage->FaceView(U, View, Rect, F.k, 0.24f, Rect.y + 34.0f))
				{
					Stage->Animate(U, false, 0.0f);
					FaceMaterials[Cell].Reset(M);
					FaceBrushes[Cell].SetResourceObject(M);
				}
			}
		}
		Stage->Retain(Shown);
		return;
	}
	// Equipment and skills.
	const ei::Database& Db = *Data->Game().db;
	TSet<int32> Cells;
	TArray<FKitView> Views;
	KitMaterials.Reset();
	int32 Slot = KitCellBase;
	const auto Item = [&](const FString& Kind, const std::string& Id, const FVector4f& Cell)
	{
		const FString Wide = UTF8_TO_TCHAR(Id.c_str());
		FKitView& V = Views.AddDefaulted_GetRef();
		V.Kind = Kind;
		V.Item = Wide;
		V.Cell = Cell;
		const bool bFit = EIOptions::Get("item_icon_fit") != 0;
		ei::hud::ItemPlace Place = ei::camp::slotPlace({Cell.X, Cell.Y, Cell.Z, Cell.W}, false, F, bFit, ei::camp::bagKind(Db, Id));
		// _layout_items: the cell under the pointer turns; a picked piece is brighter.
		ei::hud::ItemSpin& Spin = KitSpins.FindOrAdd(Kind + Wide);
		const bool bTurns = Place.spin.x != 0.0f || Place.spin.y != 0.0f || Place.spin.z != 0.0f;
		ei::hud::spinStep(Spin, bTurns && Hover == TEXT("kit:") + Kind + TEXT(":") + Wide, Dt);
		Place.angle = Spin.angle;
		const FString& Picked = Kind == TEXT("weapon") ? PickWeapon : PickBelt;
		if (CharMode == 3 && Picked == Wide) Place.addColor = {0.25f, 0.25f, 0.25f};
		Cells.Add(Slot);
		if (UMaterialInstanceDynamic* M = Stage->ItemView(Slot, Wide, Place, F.k))
		{
			KitMaterials.Emplace(M);
			V.Brush.SetResourceObject(M);
			V.Pixels = Place.pixels;
		}
		++Slot;
	};
	for (int32 I = 0; I < FMath::Min(4, int32(Draft.weapons.size())); ++I) Item(TEXT("weapon"), Draft.weapons[size_t(I)], FVector4f(I * 100.0f, 0, 100, 100));
	for (int32 I = 0; I < FMath::Min(4, int32(Draft.quick.size())); ++I) Item(TEXT("belt"), Draft.quick[size_t(I)], FVector4f(700.0f - I * 100.0f, 0, 100, 100));
	for (int32 I = 0; I < FMath::Min(8, int32(Draft.spells.size())); ++I)
	{
		// Spells are flat pictures, as in the camp's rows: spell%04d by the spell's texture.
		const ei::spells::Spell Parsed = ei::spells::parse(Db, Draft.spells[size_t(I)]);
		const int32 Texture = Parsed.proto ? int32(ei::Database::number(*Parsed.proto, "texture_type", -1.0f)) : -1;
		TStrongObjectPtr<UTexture2D>& Picture = SpellPictures.FindOrAdd(Texture);
		if (!Picture.IsValid() && Texture >= 0) Picture.Reset(EIInterfaceTexture(World, TCHAR_TO_UTF8(*FString::Printf(TEXT("spell%04d"), Texture))));
		FKitView& V = Views.AddDefaulted_GetRef();
		V.Kind = TEXT("spell");
		V.Item = UTF8_TO_TCHAR(Draft.spells[size_t(I)].c_str());
		V.Cell = FVector4f(I * 100.0f, 500, 100, 100);
		V.Brush.SetResourceObject(Picture.Get());
		AEIUnit* U = CharFigure.Get();
		V.bDim = U && !U->CanUseSpell(V.Item);
	}
	Stage->RetainItems(KitCellBase, KitCellBase + 100, Cells);
	KitViews = MoveTemp(Views);
	// The skills widget, from the character's training.
	if (!KitPerks.IsValid()) KitPerks = MakeUnique<ei::training::Perks>(Db);
	ei::play::Training T;
	T.skills = Draft.skills;
	T.perks = Draft.perks;
	KitSkills = ei::camp::skillsView(*KitPerks, T, Draft.exp, true, true, KnownScroll, AvailScroll);
	KnownScroll = KitSkills.knownScroll;
	AvailScroll = KitSkills.availScroll;
	KitLabels.Reset();
	const auto PerkTitle = [Data](const FString& Key, const FString& Fallback)
	{
		const FString Line = Data->TextLine(TEXT("perk ") + Key);
		return Line.IsEmpty() ? Fallback : Line;
	};
	for (const ei::camp::SkillLine& Row : KitSkills.lines)
	{
		const FString Code = UTF8_TO_TCHAR(Row.code.c_str());
		if (Row.kind == ei::camp::SkillLine::Skill) {KitLabels.Add(PerkTitle(Code, Code));continue;}
		const FString Fam = UTF8_TO_TCHAR(ei::training::family(Row.code).c_str());
		FString Name = PerkTitle(Fam + TEXT("0"), Fam);
		if (Row.kind == ei::camp::SkillLine::Known && Row.level >= 2)
			Name = FString::Printf(TEXT("%s (%s%d)"), *Name, UTF8_TO_TCHAR(Data->Game().text("string perk_level").c_str()), Row.level);
		KitLabels.Add(Name);
	}
	// _info_rows: the camp's own rows, from the hidden figure wearing this character's record.
	KitRows.clear();
	if (const AEIUnit* U = CharFigure.Get())
	{
		ei::camp::HeroInfo H;
		const auto& S = U->Stats;
		H.str = S.Str;
		H.dex = S.Dex;
		H.intel = S.Intel;
		H.maxHp = S.MaxHP;
		H.maxMana = S.MaxMana;
		H.actions = S.Actions;
		H.load = S.Load;
		H.maxLoad = S.MaxLoad;
		H.totalExperience = Draft.expTotal;
		// perk(): the "perk <code>" text's first line (else the code) and the rest joined, the rows' help
		// (GitHub #157; the camp's hero rows take the same).
		const auto PerkPair = [Data](const std::string& Code)
		{
			const FString Text = UTF8_TO_TCHAR(Data->Game().text("perk " + Code).c_str());
			TArray<FString> Lines;
			Text.ParseIntoArray(Lines, TEXT("\n"), true);
			std::string Title = Lines.IsEmpty() ? Code : std::string(TCHAR_TO_UTF8(*Lines[0].TrimStartAndEnd()));
			FString Body;
			for (int32 I = 1; I < Lines.Num(); ++I) Body += (I > 1 ? TEXT(" ") : TEXT("")) + Lines[I].TrimStartAndEnd();
			return std::make_pair(Title, std::string(TCHAR_TO_UTF8(*Body.TrimStartAndEnd())));
		};
		const auto Word = [Data](const std::string& Key) {return Data->Game().text("string " + Key);};
		KitRows = ei::camp::attributeRows(H, Word, PerkPair);
	}
}
void SEINetworkPanel::ReleaseCharScreens()
{
	const auto* Fe = Frontend.Get();
	UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	for (int32 Cell = 0; Cell < FaceSlots * 2; ++Cell)
	{
		FaceBrushes[Cell].SetResourceObject(nullptr);
		FaceMaterials[Cell].Reset();
	}
	for (auto& Pair : FaceUnits) if (Pair.Value.IsValid()) DestroyCharacterPreview(Pair.Value.Get());
	if (!FaceUnits.IsEmpty() || !KitViews.IsEmpty())
		if (AEIPortraits* Stage = World ? AEIPortraits::Find(World) : nullptr)
		{
			Stage->Retain({});
			Stage->RetainItems(KitCellBase, KitCellBase + 100, {});
		}
	FaceUnits.Reset();
	KitViews.Reset();
	KitMaterials.Reset();
	KitRows.clear();
	KitSkills = ei::camp::SkillsView();
}
bool SEINetworkPanel::CharBoxUp() const {return CharBox.IsValid() && CharBox->IsUp();}
void SEINetworkPanel::AskCharacterBox(const TCHAR* TitleKey, const TCHAR* TextKey, bool bOkAlone, TFunction<void(bool)> Answered)
{
	const auto* Fe = Frontend.Get();
	UGameViewportClient* Viewport = Fe ? Fe->GetGameInstance()->GetGameViewportClient() : nullptr;
	UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	auto* Data = UEIGameDataSubsystem::Get(World);
	if (!Viewport || !Data || !Data->IsOpen()) return;
	if (!CharBox.IsValid())
	{
		CharBox = SNew(SEIMessageBox);
		CharBox->SetTexture(Cast<UTexture2D>(SaveloadBrush.GetResourceObject()));
		Viewport->AddViewportWidgetContent(CharBox.ToSharedRef(), 1002);
	}
	const auto Line = [Data](const TCHAR* Key) {return FString(UTF8_TO_TCHAR(Data->Game().text(std::string("string ") + TCHAR_TO_UTF8(Key)).c_str())).TrimStartAndEnd();};
	TWeakPtr<SEINetworkPanel> Self = StaticCastSharedRef<SEINetworkPanel>(AsShared());
	CharBox->Ask(Line(TitleKey), Line(TextKey), bOkAlone, [Self, Answered](bool bYes)
	{
		Answered(bYes);
		if (const TSharedPtr<SEINetworkPanel> Panel = Self.Pin())
			if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetKeyboardFocus(Panel, EFocusCause::SetDirectly);
	});
}
int32 SEINetworkPanel::CharTipId() const
{
	if (CharMode == 1)
	{
		return Hover == TEXT("ok") ? 40100 : Hover == TEXT("cancel") ? 40101 : Hover == TEXT("char:new") ? 40200 : Hover == TEXT("char:clan") ? 40201
			: Hover == TEXT("char:delete") ? 40202 : Hover == TEXT("char:view") ? 40203 : -1;
	}
	if (CharMode == 2)
	{
		if (Hover.EndsWith(TEXT(":-1")) && Hover.StartsWith(TEXT("char:facescroll:"))) return 40400;
		if (Hover.EndsWith(TEXT(":1")) && Hover.StartsWith(TEXT("char:facescroll:"))) return 40401;
		return Hover == TEXT("ok") ? 40300 : Hover == TEXT("cancel") ? 40301 : Hover == TEXT("char:reset") ? 40302 : -1;
	}
	return Hover == TEXT("ok") ? 40500 : Hover == TEXT("cancel") ? 40501 : Hover == TEXT("char:reset") ? 40502 : -1;
}
void SEINetworkPanel::ScrollCharacters(const FVector2f& At, int32 Step, bool bEdge)
{
	// The wheel, as _gui_input's: with Shift to the list's end too.
	if (CharMode == 1)
	{
		if (At.X >= 110 && At.X < 384 && At.Y >= 250 && At.Y < 490) ScrollCharList(TEXT("list"), Step, bEdge);
	}
	else if (CharMode == 2)
	{
		// GitHub #278: without Shift a notch glides the face strip a cell, as its arrows (RowGlide::nudge).
		const int32 G = At.Y < 100 ? 0 : At.Y >= 500 ? 1 : -1;
		if (G >= 0 && !bEdge)
		{
			if (FaceTop[G] != FaceGlide[G].first()) FaceGlide[G].jump(FaceTop[G]);
			FaceGlide[G].nudge(Step);
		}
		else if (G == 0) ScrollCharList(TEXT("face0"), Step, bEdge);
		else if (G == 1) ScrollCharList(TEXT("face1"), Step, bEdge);
		else if (At.X < 200 && At.Y >= 300) ScrollCharList(TEXT("voice"), Step, bEdge);
	}
	else if (const int32 List = ei::camp::skillListAt(At.X, At.Y))
	{
		ScrollCharList(List == 1 ? TEXT("known") : TEXT("avail"), Step, bEdge);
	}
}
void SEINetworkPanel::ScrollCharList(const FString& Which, int32 Delta, bool bEdge)
{
	const auto* L = Lmp();
	if (Which == TEXT("list")) CharTop = ei::camp::scrollTarget(CharTop, Delta, (L ? L->Characters().Num() : 0) - CharRows, bEdge);
	else if (Which == TEXT("voice")) VoiceTop = ei::camp::scrollTarget(VoiceTop, Delta, CharVoices.Num() - CharVoiceRows, bEdge);
	else if (Which == TEXT("face0") || Which == TEXT("face1"))
	{
		const int32 G = Which == TEXT("face1") ? 1 : 0;
		FaceTop[G] = ei::camp::scrollTarget(FaceTop[G], Delta, CharFacesBy[G].Num() - CharCells, bEdge);
	}
	// The kit's skill lists show ten and twenty-three rows, as the camp's (SEICampScreen::ScrollSkills).
	else if (Which == TEXT("known")) KnownScroll = ei::camp::scrollTarget(KnownScroll, Delta, KitSkills.knownCount - 10, bEdge);
	else if (Which == TEXT("avail")) AvailScroll = ei::camp::scrollTarget(AvailScroll, Delta, KitSkills.availCount - 23, bEdge);
}
bool SEINetworkPanel::BeginCharScroll(const FString& Id)
{
	// _press: an arrow scrolls one step now and repeats while held, or with Shift goes to the end.
	FString Which;
	int32 Delta = 0;
	TArray<FString> Parts;
	Id.ParseIntoArray(Parts, TEXT(":"));
	if (Id.StartsWith(TEXT("char:list:"))) {Which = TEXT("list");Delta = Id.EndsWith(TEXT(":up")) ? -1 : 1;}
	else if (Id.StartsWith(TEXT("char:voices:"))) {Which = TEXT("voice");Delta = Id.EndsWith(TEXT(":up")) ? -1 : 1;}
	else if (Id.StartsWith(TEXT("char:facescroll:")) && Parts.Num() == 4) {Which = Parts[2] == TEXT("1") ? TEXT("face1") : TEXT("face0");Delta = FCString::Atoi(*Parts[3]);}
	else if (Id.StartsWith(TEXT("kit:arrow:")) && Parts.Num() == 4) {Which = Parts[2] == TEXT("1") ? TEXT("known") : TEXT("avail");Delta = FCString::Atoi(*Parts[3]);}
	if (Which.IsEmpty() || Delta == 0) return false;
	// GitHub #243: the face strips slide while held, as the camp's bag row (game.exe 0x620dd0).
	if (!bClickShift && (Which == TEXT("face0") || Which == TEXT("face1")))
	{
		ei::camp::RowGlide& Glide = FaceGlide[Which == TEXT("face1") ? 1 : 0];
		const int32 First = FaceTop[Which == TEXT("face1") ? 1 : 0];
		if (First != Glide.first()) Glide.jump(First);
		Glide.press(Delta);
		CharRepeat.stop();
		return true;
	}
	ScrollCharList(Which, Delta, bClickShift);
	if (bClickShift) CharRepeat.stop();
	else {CharRepeat.begin(Delta);CharRepeatList = Which;}
	return true;
}
void SEINetworkPanel::CharScrollReport(TMap<FString, int32>& Out) const
{
	const auto* L = Lmp();
	Out.Add(TEXT("list"), CharTop);
	Out.Add(TEXT("list_last"), FMath::Max(0, (L ? L->Characters().Num() : 0) - CharRows));
	Out.Add(TEXT("voice"), VoiceTop);
	Out.Add(TEXT("voice_last"), FMath::Max(0, CharVoices.Num() - CharVoiceRows));
	for (int32 G = 0; G < 2; ++G)
	{
		Out.Add(FString::Printf(TEXT("face%d"), G), FaceTop[G]);
		Out.Add(FString::Printf(TEXT("face%d_last"), G), FMath::Max(0, CharFacesBy[G].Num() - CharCells));
	}
	Out.Add(TEXT("known"), KnownScroll);
	Out.Add(TEXT("avail"), AvailScroll);
	Out.Add(TEXT("repeating"), CharRepeat.active() || FaceGlide[0].hold != 0 || FaceGlide[1].hold != 0 ? 1 : 0);
	for (int32 G = 0; G < 2; ++G)
	{
		Out.Add(FString::Printf(TEXT("face%d_moving"), G), FaceGlide[G].moving() ? 1 : 0);
		Out.Add(FString::Printf(TEXT("face%d_frac100"), G), FMath::RoundToInt(FaceFrac[G] * 100.0f));
	}
	Out.Add(TEXT("glide_frames"), FaceGlideFrames);
	Out.Add(TEXT("glide_max_frac100"), FMath::RoundToInt(FaceGlideMaxFrac * 100.0f));
}
void SEINetworkPanel::TickFaceGlides(float Dt, bool bHeld)
{
	// The strips follow their glide; a top set elsewhere (Shift, the wheel) makes the glide stand there.
	const bool bShown = bUp && CharMode == 2 && !CharBoxUp();
	for (int32 G = 0; G < 2; ++G)
	{
		ei::camp::RowGlide& Glide = FaceGlide[G];
		if (FaceTop[G] != Glide.first()) Glide.jump(FaceTop[G]);
		if (!bShown)
		{
			Glide.jump(FaceTop[G]);
			FaceFrac[G] = 0.0f;
			continue;
		}
		if (Glide.hold != 0 && !bHeld) Glide.release();
		Glide.tick(Dt, CharFacesBy[G].Num() - CharCells);
		FaceTop[G] = Glide.first();
		FaceFrac[G] = Glide.frac();
		if (FaceFrac[G] > 0.0f)
		{
			++FaceGlideFrames;
			FaceGlideMaxFrac = FMath::Max(FaceGlideMaxFrac, FaceFrac[G]);
		}
	}
}
void SEINetworkPanel::ReleaseFaceGlides()
{
	for (ei::camp::RowGlide& Glide : FaceGlide) if (Glide.hold != 0) Glide.release();
}
void SEINetworkPanel::PickFirstKit()
{
	const auto First = [](const std::vector<std::string>& List) {return List.empty() ? FString() : FString(UTF8_TO_TCHAR(List[0].c_str()));};
	PickWeapon = First(Draft.weapons);
	PickBelt = First(Draft.quick);
	PickSpell = First(Draft.spells);
}
void SEINetworkPanel::EnterKit()
{
	Draft.name = TCHAR_TO_UTF8(*CharName.TrimStartAndEnd());
	Draft.voice = CharVoices.IsValidIndex(VoiceIndex) ? TCHAR_TO_UTF8(*CharVoices[VoiceIndex]) : "";
	PickFirstKit();
	KitCopy = Draft;
	KnownScroll = AvailScroll = 0;
	CharMode = 3;
	Focus.Reset();
	CharTurnDir = 0;
}
// _finish: the kit cut to the chosen pieces, "<n>.mp" written, back to the selection with it selected.
void SEINetworkPanel::FinishKit()
{
	auto* L = Lmp();
	if (!L || !ei::lmp::complete(Draft)) return;
	ei::lmp::finish(Draft, TCHAR_TO_UTF8(*PickWeapon), TCHAR_TO_UTF8(*PickBelt), TCHAR_TO_UTF8(*PickSpell));
	const FString File = L->NewFileName();
	L->SaveCharacter(File, Draft);
	CharMode = 1;
	Focus.Reset();
	const auto Files = L->Characters();
	for (int32 I = 0; I < Files.Num(); ++I) if (Files[I].File == File) CharSelected = I;
	CharTop = FMath::Clamp(CharTop, FMath::Max(0, CharSelected - CharRows + 1), FMath::Max(CharSelected, 0));
}
// MpCharacter.change_face: another figure; attributes, height and the name stay; the voice list of its sex.
void SEINetworkPanel::ChangeFace(int32 Group, int32 Index)
{
	if (!CharFacesBy[Group].IsValidIndex(Index)) return;
	const ei::lmp::Character Old = Draft;
	bFemale = Group == 1;
	CharFaces = CharFacesBy[Group];
	FaceIndex = Index;
	StartCreating(CharFaces[Index]);
	Draft.str = Old.str;
	Draft.dex = Old.dex;
	Draft.intel = Old.intel;
	Draft.height = Old.height;
	ei::lmp::reshape(Draft);
	VoiceTop = 0;
}
void SEINetworkPanel::TickCharFigure(float K)
{
	// The figure of the selected character, or of the one being made, in its armour and weapons.
	auto* L = Lmp();
	const auto* Fe = Frontend.Get();
	UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	if (!L || !World) return;
	ei::lmp::Character C;
	bool bAny = false;
	if (CharMode >= 2)
	{
		C = Draft;
		if (CharMode == 2 && C.weapons.size() > 1) C.weapons.resize(1);
		bAny = !C.prototype.empty();
	}
	else
	{
		const auto Files = L->Characters();
		if (Files.IsValidIndex(CharSelected)) {C = Files[CharSelected].C;bAny = true;}
	}
	if (!bAny)
	{
		ReleaseCharFigure();
		return;
	}
	const FString Key = UEILmpSubsystem::ToJson(C);
	if (Key != CharFigureKey || !CharFigure.IsValid())
	{
		FEISavedUnit R;
		FString Error;
		if (!L->MakeRecord(C, R, Error)) {ReleaseCharFigure();return;}
		AEIUnit* U = CharFigure.Get();
		if (U && U->Prototype != R.Prototype) {DestroyCharacterPreview(U);U = nullptr;}
		if (!U) U = SpawnCharacterPreview(World, R);
		if (!U) return;
		GetDefault<AEIPlayGameMode>()->ApplyRecord(U, R);
		// The build (Strength wider, Dexterity thinner, Height taller) is the spawn's complexion, which ApplyRecord
		// leaves: a changed one rebuilds the figure in place, as a strength buff does (GitHub #155).
		if (!U->SpawnRecord.Complexion.Equals(R.LookComplexion, 1e-6))
		{
			U->SpawnRecord.Complexion = R.LookComplexion;
			U->RebuildFigure(true);
		}
		U->RefreshLoad();
		CharFigure = U;
		CharFigureKey = Key;
		CharDollProto = R.Prototype;
	}
	AEIPortraits* Stage = AEIPortraits::Get(World);
	// Paperdoll._camp_transform: past the room's middle the figure also leans, 0.15 x pi / 2.
	if (Stage) Stage->DollLean = CharMode == 1 ? 0.15f * PI * 0.5f : 0.0f;
	UMaterialInstanceDynamic* M = Stage && CharMode <= 2 && !CharBoxUp() ? Stage->Doll(CharFigure.Get(), CharTurn, K) : nullptr;
	if (Stage && !M) Stage->ReleaseDoll();
	CharDoll.Reset(M);
	CharDollBrush.SetResourceObject(M);
	CharDollFrames += M ? 1 : 0;
}
void SEINetworkPanel::ReleaseCharFigure()
{
	const auto* Fe = Frontend.Get();
	if (UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr)
		if (AEIPortraits* Stage = AEIPortraits::Find(World)) Stage->ReleaseDoll();
	DestroyCharacterPreview(CharFigure.Get());
	CharFigure = nullptr;
	CharDoll.Reset();
	CharDollBrush.SetResourceObject(nullptr);
	CharFigureKey.Reset();
}
void SEINetworkPanel::CloseCharacters()
{
	HeldCreationTarget.Reset();
	CharTurnDir = 0;
	if (CharMode == 2) {CharMode = 1;Focus.Reset();return;}
	if (CharMode == 3) {Draft = KitCopy;CharMode = 2;Focus = TEXT("charname");return;}
	if (CharMode == 5)
	{
		const auto* Front = Frontend.Get();
		UWorld* CampWorld = Front ? Front->GetGameInstance()->GetWorld() : nullptr;
		UEICampSubsystem* Camp = CampWorld ? CampWorld->GetSubsystem<UEICampSubsystem>() : nullptr;
		if (Camp && Camp->IsStandIn()) Camp->Close();
		else CloseViewCamp();
		return;
	}
	if (CharMode == 4)
	{
		// _close_camp: the character's record saved back.
		if (auto* L = Lmp()) L->SaveCharacter(ViewFile, Draft);
		CharMode = 1;
		return;
	}
	CharMode = 0;
	Focus.Reset();
	ReleaseCharFigure();
	ReleaseCharScreens();
	if (auto* L = Lmp()) L->UseCharacterData(false);
}
bool SEINetworkPanel::OpenViewCamp()
{
	auto* L = Lmp();
	const auto* Fe = Frontend.Get();
	UWorld* World = Fe ? Fe->GetGameInstance()->GetWorld() : nullptr;
	UEICampSubsystem* Camp = World ? World->GetSubsystem<UEICampSubsystem>() : nullptr;
	if (!L || !Camp) return false;
	FEISavedUnit R;
	FString Error;
	if (!L->MakeRecord(Draft, R, Error)) return false;
	AEIUnit* U = SpawnCharacterPreview(World, R);
	if (!U) return false;
	GetDefault<AEIPlayGameMode>()->ApplyRecord(U, R);
	// The party state stands apart: the menu keeps its own game state, nothing ticks it.
	AGameStateBase* MenuState = World->GetGameState();
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>(AEIPlayGameState::StaticClass(), FTransform::Identity, Spawn);
	World->SetGameState(MenuState);
	if (!State)
	{
		U->Destroy();
		return false;
	}
	State->SetActorTickEnabled(false);
	State->Money = Draft.money;  // MpCampHost: the record's money; the bag starts empty and is not kept
	ViewUnit = U;
	ViewState = State;
	CharTurnDir = 0;
	CharMode = 5;
	const TWeakPtr<SEINetworkPanel> Self = StaticCastSharedRef<SEINetworkPanel>(AsShared());
	Camp->OpenStandIn(U, State, [Self] { if (const TSharedPtr<SEINetworkPanel> Panel = Self.Pin()) Panel->CloseViewCamp(); });
	if (!Camp->IsStandIn())
	{
		ViewUnit = nullptr;
		ViewState = nullptr;
		State->Destroy();
		U->Destroy();
		CharMode = 1;
		return false;
	}
	// CampView covers the screen; the selection returns when it closes.
	SetVisibility(EVisibility::Collapsed);
	return true;
}
void SEINetworkPanel::ChooseVoice(int32 Index)
{
	if (CharVoices.IsEmpty()) return;
	VoiceIndex = FMath::Clamp(Index, 0, CharVoices.Num() - 1);
	// The voice says one of its lines (GitHub #154), from the keys as from a click.
	if (const auto* Fe = Frontend.Get())
		if (!UEIAudioSubsystem::VoicePreview(Fe->GetGameInstance()->GetWorld(), CharVoices[VoiceIndex]).IsEmpty()) PreviewedVoice = CharVoices[VoiceIndex];
}
void SEINetworkPanel::CloseViewCamp()
{
	auto* L = Lmp();
	AEIUnit* U = ViewUnit.Get();
	AEIPlayGameState* State = ViewState.Get();
	if (U && L)
	{
		// _save_view: the hero as the camp left it (kit, skills, experience) and the money.
		FEISavedUnit S;
		U->SaveState(S);
		L->ReadRecord(S, State ? State->Money : Draft.money, Draft);
		if (L->SaveCharacter(ViewFile, Draft)) ++ViewSaves;
	}
	if (U) U->Destroy();
	if (State) State->Destroy();
	ViewUnit = nullptr;
	ViewState = nullptr;
	if (CharMode == 5) CharMode = 1;
	SetVisibility(EVisibility::Visible);
	FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
}
void SEINetworkPanel::StartCreating(const FString& Prototype)
{
	auto* L = Lmp();
	if (!L || !L->NewCharacter(Prototype, Draft)) return;
	KitWeapons = Draft.weapons;
	KitBelt = Draft.quick;
	KitSpells = Draft.spells;
	WeaponIndex = BeltIndex = SpellIndex = 0;
	CharVoices = L->Voices(bFemale);
	VoiceIndex = 0;
}
bool SEINetworkPanel::StepCreationPoint(const FString& Id, bool bPress)
{
	bool bChanged = false;
	const bool bMinus = Id.StartsWith(TEXT("char:minus:"));
	if (CharMode == 2 && (bMinus || Id.StartsWith(TEXT("char:plus:"))))
	{
		const int32 Delta = bMinus ? -1 : 1;
		const FString What = Id.RightChop(bMinus ? 11 : 10);
		if (What == TEXT("height"))
		{
			const float Height = FMath::Clamp(Draft.height + Delta * 0.01f, 0.0f, 1.0f);
			bChanged = !FMath::IsNearlyEqual(Draft.height, Height);
			Draft.height = Height;
		}
		else
		{
			const int32 Attribute = What == TEXT("str") ? 0 : What == TEXT("dex") ? 1 : What == TEXT("int") ? 2 : INDEX_NONE;
			bChanged = ei::lmp::stepAttr(Draft, Attribute, Delta);
		}
	}
	else if ((CharMode == 3 || CharMode == 4) && Id.StartsWith(TEXT("kit:line:")))
	{
		const int32 Index = FCString::Atoi(*Id.RightChop(9));
		if (size_t(Index) < KitSkills.lines.size() && KitSkills.lines[size_t(Index)].kind == ei::camp::SkillLine::Skill)
		{
			ei::play::Training Training;
			Training.skills = Draft.skills;
			bChanged = ei::training::raiseSkill(Training, Draft.exp, Index);
			if (bChanged) Draft.skills = Training.skills;
		}
	}
	if (bChanged && bPress && CharMode != 4)
	{
		// A tap applies once. A hold has a deliberate delay before spending more points.
		HeldCreationTarget = Id;
		HeldCreationDelay = 0.75f;
	}
	return bChanged;
}
void SEINetworkPanel::PressCharacter(const FString& Id)
{
	auto* L = Lmp();
	const auto* Fe = Frontend.Get();
	if (!L || !Fe) return;
	UWorld* World = Fe->GetGameInstance()->GetWorld();
	// sfx.res names them buttons\<screen>\<name>.wav (GitHub #226: without the folder none was found, all silent).
	const auto Sound = [World](const TCHAR* Wav) {UEIAudioSubsystem::Ui(World, FString(TEXT("buttons\\")) + Wav);};
	if (Id == TEXT("cancel")) {CloseCharacters();return;}
	// The painted arrows turn the figure while held (a test driver's press: one step).
	if (Id == TEXT("char:turnleft") || Id == TEXT("char:turnright"))
	{
		Sound(TEXT("camp\\move.wav"));
		CharTurnDir = Id == TEXT("char:turnleft") ? 1 : -1;
		CharTurn += float(CharTurnDir) * 0.1f;
		return;
	}
	if (BeginCharScroll(Id)) return;
	if (CharMode == 1)
	{
		const auto Files = L->Characters();
		if (Id == TEXT("ok"))
		{
			if (bEditClan && Files.IsValidIndex(CharSelected))
			{
				// Enter in the clan box keeps it (MpCharacter.with_clan).
				ei::lmp::Character C = Files[CharSelected].C;
				C.clan = TCHAR_TO_UTF8(*CharClan.TrimStartAndEnd());
				L->SaveCharacter(Files[CharSelected].File, C);
				bEditClan = false;
				Focus.Reset();
				return;
			}
			if (Files.IsValidIndex(CharSelected))
			{
				Sound(TEXT("messbox\\ok.wav"));
				L->SelectCharacter(Files[CharSelected].File);
				CloseCharacters();
			}
			// _accept: no character, the box with the check alone.
			else AskCharacterBox(TEXT("lmp_no_pers"), TEXT("lmp_no_pers_msg"), true, [](bool) {});
			return;
		}
		if (bEditClan) return;  // the clan box takes the keys and nothing else
		if (Id == TEXT("char:new"))
		{
			Sound(TEXT("save\\select.wav"));
			bFemale = false;
			CharFaces = CharFacesBy[0];
			FaceIndex = 0;
			CharName.Reset();
			CharClan.Reset();
			if (CharFaces.IsEmpty()) return;
			StartCreating(CharFaces[0]);
			VoiceTop = 0;
			CharMode = 2;
			Focus = TEXT("charname");
			return;
		}
		if (Id == TEXT("char:clan") && Files.IsValidIndex(CharSelected))
		{
			Sound(TEXT("save\\select.wav"));
			bEditClan = true;
			CharClan = UTF8_TO_TCHAR(Files[CharSelected].C.clan.c_str());
			Focus = TEXT("charclan");
			return;
		}
		if (Id == TEXT("char:delete") && Files.IsValidIndex(CharSelected))
		{
			Sound(TEXT("save\\select.wav"));
			const FString File = Files[CharSelected].File;
			TWeakObjectPtr<UEILmpSubsystem> Weak(L);
			int32* Selected_ = &CharSelected;
			AskCharacterBox(TEXT("lmp_deletepers"), TEXT("lmp_deletepers_msg"), false, [Weak, File, Selected_](bool bYes)
			{
				if (!bYes || !Weak.IsValid()) return;
				Weak->DeleteCharacter(File);
				*Selected_ = FMath::Min(*Selected_, Weak->Characters().Num() - 1);
			});
			return;
		}
		if (Id == TEXT("char:view") && Files.IsValidIndex(CharSelected))
		{
			// MpCampHost: the saved character's experience to spend; written back on leaving.
			Sound(TEXT("save\\select.wav"));
			Draft = Files[CharSelected].C;
			ViewFile = Files[CharSelected].File;
			KitCopy = Draft;
			KnownScroll = AvailScroll = 0;
			// The camp screen on the character; the skills page only when it cannot open.
			if (!OpenViewCamp()) CharMode = 4;
			return;
		}
		if (Id.StartsWith(TEXT("char:")))
		{
			Sound(TEXT("save\\select.wav"));
			CharSelected = FCString::Atoi(*Id.RightChop(5));
			CharTurn = 0.0f;
			bEditClan = false;
			Focus.Reset();
		}
		return;
	}
	if (CharMode == 2)
	{
		if (Id == TEXT("field:charname")) {Focus = TEXT("charname");return;}
		if (Id == TEXT("ok"))
		{
			if (!OkEnabled()) {Sound(TEXT("messbox\\cancel.wav"));return;}
			Sound(TEXT("messbox\\ok.wav"));
			EnterKit();
			return;
		}
		if (Id == TEXT("char:reset"))
		{
			// case 4: the first male face, 25s, 0.7, no name.
			Sound(TEXT("messbox\\cancel.wav"));
			bFemale = false;
			CharFaces = CharFacesBy[0];
			FaceIndex = 0;
			CharName.Reset();
			if (!CharFaces.IsEmpty()) StartCreating(CharFaces[0]);
			VoiceTop = 0;
			return;
		}
		if (Id.StartsWith(TEXT("char:face:")))
		{
			TArray<FString> Parts;
			Id.ParseIntoArray(Parts, TEXT(":"));
			Sound(TEXT("battle\\on_off.wav"));
			ChangeFace(FCString::Atoi(*Parts[2]), FCString::Atoi(*Parts[3]));
			return;
		}
		if (Id.StartsWith(TEXT("char:voice:")))
		{
			Sound(TEXT("save\\select.wav"));
			ChooseVoice(FCString::Atoi(*Id.RightChop(11)));
			return;
		}
		if (Id.StartsWith(TEXT("char:minus:")) || Id.StartsWith(TEXT("char:plus:")))
		{
			Sound(TEXT("camp\\perk.wav"));
			StepCreationPoint(Id, true);
		}
		return;
	}
	// Equipment and skills, or View.
	if (Id == TEXT("ok"))
	{
		Sound(TEXT("messbox\\ok.wav"));
		if (CharMode == 3) FinishKit();
		else CloseCharacters();
		return;
	}
	if (Id == TEXT("char:reset"))
	{
		Sound(TEXT("messbox\\cancel.wav"));
		Draft = KitCopy;
		PickFirstKit();
		return;
	}
	if (Id.StartsWith(TEXT("kit:line:")))
	{
		const int32 I = FCString::Atoi(*Id.RightChop(9));
		if (size_t(I) >= KitSkills.lines.size() || !KitPerks.IsValid()) return;
		const ei::camp::SkillLine Row = KitSkills.lines[size_t(I)];
		if (Row.kind == ei::camp::SkillLine::Skill)
		{
			Sound(StepCreationPoint(Id, true) ? TEXT("camp\\perk.wav") : TEXT("messbox\\cancel.wav"));
			return;
		}
		ei::play::Training T;
		T.skills = Draft.skills;
		T.perks = Draft.perks;
		bool bOk = false;
		// An available family's first rank, or a known family's next one (its plate; GitHub #158).
		if (Row.kind == ei::camp::SkillLine::Available || (Row.kind == ei::camp::SkillLine::Known && Row.plate))
			bOk = KitPerks->learn(T, Draft.exp, Row.target);
		else return;  // a known family at its last rank: its help only
		Sound(bOk ? TEXT("camp\\perk.wav") : TEXT("messbox\\cancel.wav"));
		Draft.skills = T.skills;
		Draft.perks = T.perks;
		return;
	}
	if (Id.StartsWith(TEXT("kit:")) && CharMode == 3)
	{
		FString Rest = Id.RightChop(4), Kind, Item;
		if (!Rest.Split(TEXT(":"), &Kind, &Item)) return;
		Sound(TEXT("messbox\\ok.wav"));
		(Kind == TEXT("weapon") ? PickWeapon : Kind == TEXT("belt") ? PickBelt : PickSpell) = Item;
	}
}
void SEINetworkPanel::PressChess(const FString& Id, int32 Dir)
{
	auto* Fe = Frontend.Get();
	auto* C = Chess();
	if (!Fe || !C) return;
	if (Id == TEXT("arena_mode"))
	{
		if (!C->AstralRoot.IsEmpty()) C->ArenaMode = C->ArenaMode == 2 ? 1 : 2;
		C->Commander = UTF8_TO_TCHAR(ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2).c_str());
		return;
	}
	if (Id == TEXT("skin"))
	{
		// ArenaOnlinePanel._activate: the character's appearances in turn.
		const std::string Now = ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2);
		const std::vector<std::string> Ids = ei::arena::ui::commanderSkins(Now.substr(0, Now.find(':')));
		const int32 At = int32(std::find(Ids.begin(), Ids.end(), Now) - Ids.begin());
		const int32 N = int32(Ids.size());
		C->Commander = UTF8_TO_TCHAR(Ids[size_t(((At < N ? At : 0) + (Dir < 0 ? -1 : 1) + N) % N)].c_str());
		return;
	}
	if (Id == TEXT("commander"))
	{
		const std::vector<std::string> All = ChessCommanders(C->ArenaMode == 2);
		const std::string Now = ei::arena::validCommander(TCHAR_TO_UTF8(*C->Commander), C->ArenaMode == 2);
		const int32 At = int32(std::find(All.begin(), All.end(), Now.substr(0, Now.find(':'))) - All.begin());
		const int32 N = int32(All.size());
		C->Commander = UTF8_TO_TCHAR(All[size_t(((At < N ? At : 0) + (Dir < 0 ? -1 : 1) + N) % N)].c_str());
		return;
	}
	if (Id == TEXT("stop"))
	{
		C->Close();
		if (Fe->Lan()) Fe->Lan()->Stop();
		Fe->Status.Reset();
		C->Status.Reset();
		return;
	}
	if (Id != TEXT("primary")) return;
	Fe->Status.Reset();
	C->PlayerName = Fe->PlayerName;
	if (C->Active()) {C->Primary();return;}
	const std::string Clean = ei::netmenu::cleanName(TCHAR_TO_UTF8(*Fe->PlayerName));
	if (Clean.empty()) {Fe->Status = EIText::T(TEXT("Type your name first."));return;}
	Fe->PlayerName = UTF8_TO_TCHAR(Clean.c_str());
	Fe->SaveProfile();
	C->PlayerName = Fe->PlayerName;
	FString Error;
	if (Fe->Page == Page::HostChess)
	{
		C->Password = Fe->HostPassword;
		if (!C->Host(Error)) {Fe->Status = Error;return;}
		if (Fe->Lan()) Fe->Lan()->Listen();
	}
	else
	{
		if (ei::netmenu::strip(TCHAR_TO_UTF8(*Fe->Address)).empty())
		{
			Fe->Status = EIText::T(TEXT("Type the host's address first."));
			Focus = TEXT("addr");
			return;
		}
		C->Password = Fe->JoinPassword;
		Focus.Reset();
		if (!C->Join(Fe->Address, Error)) {Fe->Status = Error;return;}
		Fe->RememberAddress(Fe->Address);
		if (Fe->Lan()) Fe->Lan()->Scan(false);
	}
}

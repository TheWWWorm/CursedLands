// OnPaint's character screens (ui/mp_char_panel.gd), inside SEINetworkPanel::OnPaint, in its 800 x 600 units:
// 1 the selection, 2 creation, 3 equipment and skills, 4 View: a saved character's skills and experience.
const auto* CharLmp = Lmp();
auto* CharData = UEIGameDataSubsystem::Get(Fe->GetGameInstance()->GetWorld());
// _txt: the text's first line, else the fallback.
const auto LmpLine = [&](const char* Key, const TCHAR* Fallback)
{
	const FString T = CharData && CharData->IsOpen() ? FString(UTF8_TO_TCHAR(CharData->Game().text(Key).c_str())).TrimStartAndEnd() : FString();
	TArray<FString> Lines;
	T.ParseIntoArray(Lines, TEXT("\n"), true);
	return Lines.IsEmpty() ? EIText::T(Fallback) : Lines[0].TrimStartAndEnd();
};
// _desc: the whole text on one line.
const auto LmpDesc = [&](const std::string& Key)
{
	const FString T = CharData && CharData->IsOpen() ? FString(UTF8_TO_TCHAR(CharData->Game().text(Key).c_str())) : FString();
	TArray<FString> Lines;
	T.ParseIntoArray(Lines, TEXT("\n"), true);
	for (FString& L : Lines) L.TrimStartAndEndInline();
	return FString::Join(Lines, TEXT(" "));
};
// _perk: the "perk <code>" text's title and description.
const auto PerkPair = [&](const FString& Code)
{
	const FString T = CharData && CharData->IsOpen() ? FString(UTF8_TO_TCHAR(CharData->Game().text(TCHAR_TO_UTF8(*(TEXT("perk ") + Code))).c_str())) : FString();
	TArray<FString> Lines;
	T.ParseIntoArray(Lines, TEXT("\n"), true);
	for (FString& L : Lines) L.TrimStartAndEndInline();
	const FString Title = Lines.IsEmpty() ? Code : Lines[0];
	if (!Lines.IsEmpty()) Lines.RemoveAt(0);
	return TPair<FString, FString>(Title, FString::Join(Lines, TEXT(" ")));
};
// Interface800.sprite: a piece of a 256-unit sheet.
const auto Sheet = [&](const FSlateBrush& Brush, float X, float Y, float W, float H, float U0, float V0, float U1, float V1, const FColor& Tint = FColor::White, int32 L = 1)
{
	const float Uv[4] = {U0, V0, U1, V1};
	D.Sprite(Brush, FVector4f(X, Y, W, H), Uv, Tint, L);
};
// Interface800.vbar: the track, the arrows and the thumb, when the list can scroll.
const auto VBar = [&](const FVector4f& R, int32 Pos, int32 MaxPos, const FString& Id)
{
	if (MaxPos <= 0) return;
	const float X2 = R.X + R.Z, Y1 = R.Y, Y2 = R.Y + R.W;
	Sheet(ScrollbarBrush, X2 - 8, Y1 + 4, 6, Y2 - Y1 - 8, 8, 4, 32, 252, FColor::White, 3);
	Sheet(ScrollbarBrush, X2 - 10, Y1, 10, 12, 40, 176, 80, 128, FColor::White, 3);
	Sheet(ScrollbarBrush, X2 - 10, Y2 - 12, 10, 12, 40, 128, 80, 176, FColor::White, 3);
	const float Ty = Y1 + 26.0f + float(Pos) * (R.W - 52.0f) / float(MaxPos);
	Sheet(ScrollbarBrush, X2 - 10, Ty - 14, 10, 28, 40, 8, 80, 120, FColor::White, 3);
	Target(Id + TEXT(":up"), FVector4f(X2 - 10, Y1, 10, 12));
	Target(Id + TEXT(":down"), FVector4f(X2 - 10, Y2 - 12, 10, 12));
};
// Paperdoll.set_camp_place: the room's figure at pixel Px of the screen, clipped to one rect.
const auto DrawCharFigure = [&](float Px, const FVector4f& Clip)
{
	if (!CharDollBrush.GetResourceObject()) return;
	const ei::hud::Rect Doll = ei::camp::DollRect;
	Out.PushClip(FSlateClippingZone(FSlateRect(Abs.X + F.x(Clip.X), Abs.Y + F.y(Clip.Y), Abs.X + F.x(Clip.X + Clip.Z), Abs.Y + F.y(Clip.Y + Clip.W))));
	FSlateDrawElement::MakeBox(Out, Layer + 2, D.At(Px - Doll.w * 0.5f, Doll.y, Doll.w, Doll.h), &CharDollBrush, AEIPortraits::SlateEffect);
	Out.PopClip();
};
// The room behind a figure: campm1..4 from the UV origin (U0, 28).
const auto EditLine = [&](const FVector4f& R, const FString& S, const FLinearColor& Col, bool bCentred)
{
	D.Text(R, S, 1, Col, bCentred ? 1 : 0);
	if (FMath::Fmod(FPlatformTime::Seconds() - CaretStart, 1.0) < 0.5)
	{
		const float W = NetWidth(S, D.FontPx(1)) / F.k;
		const float X = bCentred ? R.X + (R.Z + W) * 0.5f : R.X + W + 1.0f;
		D.Fill(FVector4f(X, R.Y, FMath::Max(1.0f, FMath::RoundToFloat(F.k)) / F.k, R.W), FColor(0xff, 0xb3, 0x31), 3);
	}
};
ShownHelp.Reset();
const auto CharHelp = [&](const FString& Title, const FString& Body)
{
	ShownHelp = Title + TEXT("|") + Body;
	D.Block(FVector4f(615, 110, 170, 30), Title, 0, FLinearColor::White, 2, 1);
	D.Block(FVector4f(615, 140, 170, 280), Body, 0, NetText, 99, 1);
};
// _draw_backdrop: the campinfo surface in 200-wide columns.
const auto Backdrop = [&](const TArray<float>& Cols)
{
	for (const float X : Cols)
	{
		for (int32 Xi = 0; Xi < 2; ++Xi) for (int32 Yi = 0; Yi < 4; ++Yi) Sheet(CampInfoBrush, X + Xi * 100, 100 + Yi * 100, 100, 100, 14, 14, 114, 114, FColor::White, 0);
		for (int32 Yi = 0; Yi < 4; ++Yi)
		{
			Sheet(CampInfoBrush, X, 100 + Yi * 100, 21, 100, 254, 76, 233, 176);
			Sheet(CampInfoBrush, X + 179, 100 + Yi * 100, 21, 100, 233, 76, 254, 176);
		}
		Sheet(CampInfoBrush, X, 100, 100, 30, 254, 2, 154, 32);
		Sheet(CampInfoBrush, X + 100, 100, 100, 30, 154, 2, 254, 32);
		Sheet(CampInfoBrush, X, 470, 100, 30, 254, 32, 154, 2);
		Sheet(CampInfoBrush, X + 100, 470, 100, 30, 154, 32, 254, 2);
	}
};
const auto Divider = [&](float Y)
{
	Sheet(CampInfoBrush, 0, Y - 20, 100, 40, 254, 34, 154, 74);
	Sheet(CampInfoBrush, 100, Y - 20, 100, 40, 154, 34, 254, 74);
};
const auto NamePlate = [&]
{
	Sheet(CampInfoBrush, 14, 110, 86, 50, 231, 76, 145, 136);
	Sheet(CampInfoBrush, 100, 110, 86, 50, 145, 76, 231, 136);
};
const auto Icons = [&](bool bDimNext)
{
	Sheet(CampInfoBrush, 620, 430, 40, 40, 2, 152, 42, 192, FColor::White, 2);
	Sheet(CampInfoBrush, 680, 430, 40, 40, 84, 152, 124, 192, FColor::White, 2);
	Sheet(CampInfoBrush, 740, 430, 40, 40, 43, 152, 83, 192, bDimNext ? FColor(128, 128, 128) : FColor::White, 2);
	Target(TEXT("cancel"), FVector4f(620, 430, 40, 40));
	Target(TEXT("char:reset"), FVector4f(680, 430, 40, 40));
	Target(TEXT("ok"), FVector4f(740, 430, 40, 40));
};
// _pick_frame: the olive frame of a picked cell, 5 units wide, 10 inside it.
const auto PickFrame = [&](const FVector4f& Cell)
{
	const FColor Pick(0x8c, 0x8a, 0x31);
	const float X = Cell.X + 10.0f, Y = Cell.Y + 10.0f, W = Cell.Z - 20.0f, H = Cell.W - 20.0f;
	D.Fill(FVector4f(X, Y, W, 5), Pick, 3);
	D.Fill(FVector4f(X, Y + H - 5, W, 5), Pick, 3);
	D.Fill(FVector4f(X, Y + 5, 5, H - 10), Pick, 3);
	D.Fill(FVector4f(X + W - 5, Y + 5, 5, H - 10), Pick, 3);
};
const FLinearColor CharDim(FColor(0x82, 0x82, 0x82));
const FColor CharSelectBar = NetBar;
if (CharMode == 1)
{
	// _draw_select: the room cropped to the right panel, its frame, the commands, the list.
	Sheet(CampMBrush[0], 410, 100, 145, 200, 83, 28, 228, 228);
	Sheet(CampMBrush[1], 555, 100, 145, 200, 28, 28, 173, 228);
	Sheet(CampMBrush[2], 410, 300, 145, 200, 83, 28, 228, 228);
	Sheet(CampMBrush[3], 555, 300, 145, 200, 28, 28, 173, 228);
	D.Frame(FVector4f(405, 95, 300, 410), SaveloadBrush);
	D.Panel(FVector4f(100, 100, 290, 120), SaveloadBrush);
	D.Panel(FVector4f(100, 240, 290, 260), SaveloadBrush);
	const FString Labels[4] = {LmpLine("string lmp_pers_new", TEXT("New")), LmpLine("string lmp_pers_rename", TEXT("Change clan")),
		LmpLine("string lmp_pers_delete", TEXT("Delete")), LmpLine("string lmp_pers_redress", TEXT("View"))};
	const TCHAR* Ids[4] = {TEXT("char:new"), TEXT("char:clan"), TEXT("char:delete"), TEXT("char:view")};
	for (int32 I = 0; I < 4; ++I)
	{
		Sheet(SaveloadBrush, 180, 115 + 24 * I, 130, 19, PlateUv[0], PlateUv[1], PlateUv[2], PlateUv[3], FColor::White, 3);
		D.Text(FVector4f(100, 116 + 24 * I, 290, 20), Labels[I], 1, FLinearColor::White, 1);
		Target(Ids[I], FVector4f(180, 112 + 24 * I, 130, 24));
	}
	const TArray<UEILmpSubsystem::FFile> Files = CharLmp ? CharLmp->Characters() : TArray<UEILmpSubsystem::FFile>();
	for (int32 K = 0; K < CharRows; ++K)
	{
		const int32 I = CharTop + K;
		if (!Files.IsValidIndex(I)) break;
		const FVector4f Rr(110, 250 + 24 * K, 260, 24);
		Target(FString::Printf(TEXT("char:%d"), I), Rr);
		if (I == CharSelected) D.Fill(Rr, CharSelectBar);
		D.Text(FVector4f(112, 253 + 24 * K, 253, 20), CharLmp->Title(Files[I].C), 1, NetText);
	}
	VBar(FVector4f(110, 250, 274, 240), CharTop, Files.Num() - CharRows, TEXT("char:list"));
	Target(TEXT("char:turnleft"), FVector4f(455, 470, 30, 30));
	Target(TEXT("char:turnright"), FVector4f(625, 470, 30, 30));
	if (Files.IsValidIndex(CharSelected))
	{
		DrawCharFigure(555.0f, FVector4f(410, 100, 290, 400));
		if (bEditClan)
		{
			D.Text(FVector4f(425, 110, 130, 16), UTF8_TO_TCHAR(Files[CharSelected].C.name.c_str()) + FString(TEXT(" | ")), 1, NetText, 2);
			EditLine(FVector4f(558, 110, 137, 16), CharClan, NetText, false);
		}
	}
	const FVector4f CharOk(163, 526, 74, 48), CharCancel(563, 526, 74, 48);
	D.Sprite(SaveloadBrush, CharOk, OkUvs, FColor::White);
	D.Sprite(SaveloadBrush, CharCancel, CancelUvs, FColor::White);
	Target(TEXT("ok"), CharOk);
	Target(TEXT("cancel"), CharCancel);
}
else if (CharMode == 2)
{
	// _draw_create: an opaque camp-style screen, black margins outside the fitted frame.
	FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor::Black);
	Backdrop({0.0f, 600.0f});
	for (int32 Q = 0; Q < 4; ++Q) Sheet(CampMBrush[Q], 200 + (Q % 2) * 200, 100 + (Q / 2) * 200, 200, 200, 28, 28, 228, 228);
	Divider(300);
	// The face strips: cells on InventoryM01, end caps with the arrows while they can scroll.
	for (int32 Group = 0; Group < 2; ++Group)
	{
		const float Y0 = Group == 0 ? 0.0f : 500.0f;
		const TArray<FString>& List = CharFacesBy[Group];
		// GitHub #243 (game.exe 0x629ab0): the cells, faces and pick frame a fraction of a cell along, the eighth
		// coming in, clipped to the cells between the end caps. Clicks keep the whole-cell layout, as the camp's.
		const float Frac = FaceFrac[Group];
		Out.PushClip(FSlateClippingZone(FSlateRect(Abs.X + F.x(50), Abs.Y + F.y(Y0), Abs.X + F.x(750), Abs.Y + F.y(Y0 + 100))));
		for (int32 I = 0; I < FaceSlots; ++I)
		{
			if (I == CharCells && Frac <= 0.0f) break;
			const float X = 50.0f + (float(I) - Frac) * 100.0f;
			Sheet(InventoryBrush, X, Y0, 100, 100, 14, 14, 114, 114);
			const int32 K = FaceTop[Group] + I;
			if (!List.IsValidIndex(K)) continue;
			const FVector4f Cell(X, Y0, 100, 100);
			if (I < CharCells) Target(FString::Printf(TEXT("char:face:%d:%d"), Group, K), FVector4f(50 + I * 100, Y0, 100, 100));
			const FSlateBrush& FaceBrush = FaceBrushes[Group * FaceSlots + I];
			if (FaceBrush.GetResourceObject())
				FSlateDrawElement::MakeBox(Out, Layer + 2, D.At(Cell.X + 15, Cell.Y + 15, 70, 70), &FaceBrush, AEIPortraits::SlateEffect);
			if (List[K] == UTF8_TO_TCHAR(Draft.prototype.c_str())) PickFrame(Cell);
		}
		Out.PopClip();
		// 0x629ab0 dims an end cap by the shown position: the left once it leaves 0, the right until count - 7.
		const float Shown = float(FaceTop[Group]) + Frac;
		const bool bLeft = Shown > 0.0f, bRight = Shown < float(List.Num() - CharCells);
		Sheet(InventoryBrush, 0, Y0, 50, 100, bLeft ? 242 : 192, 14, bLeft ? 192 : 142, 114);
		Sheet(InventoryBrush, 750, Y0, 50, 100, bRight ? 192 : 142, 14, bRight ? 242 : 192, 114);
		Target(FString::Printf(TEXT("char:facescroll:%d:-1"), Group), FVector4f(30, Y0 + 35, 20, 30));
		Target(FString::Printf(TEXT("char:facescroll:%d:1"), Group), FVector4f(750, Y0 + 35, 20, 30));
	}
	NamePlate();
	Target(TEXT("field:charname"), FVector4f(-4, 123, 208, 24));
	EditLine(FVector4f(0, 127, 200, 16), CharName, FLinearColor::White, true);
	// The attributes, the balance, the height: "-" and "+" on their plates.
	const auto Pm = [&](float Y, const FString& Id, bool bMinus, bool bPlus)
	{
		for (int32 I = 0; I < 2; ++I)
		{
			Sheet(CampInfoBrush, 140 + 20 * I, Y, 20, 15, 144, 177, 164, 192, FColor::White, 2);
			const bool bOk = I == 0 ? bMinus : bPlus;
			D.Text(FVector4f(140 + 20 * I, Y - 1, 20, 15), I == 0 ? TEXT("-") : TEXT("+"), 0, bOk ? NetText : CharDim, 1);
			Target((I == 0 ? TEXT("char:minus:") : TEXT("char:plus:")) + Id, FVector4f(140 + 20 * I, Y, 20, 15));
		}
	};
	const struct {const TCHAR* Id; const TCHAR* Perk; float Y; int32 Value;} Attrs[3] = {
		{TEXT("str"), TEXT("strength"), 165, Draft.str}, {TEXT("dex"), TEXT("dexterity"), 180, Draft.dex}, {TEXT("int"), TEXT("intelligence"), 195, Draft.intel}};
	for (const auto& A : Attrs)
	{
		D.Text(FVector4f(20, A.Y, 120, 15), PerkPair(A.Perk).Key, 0, NetText);
		D.Text(FVector4f(20, A.Y, 110, 15), FString::FromInt(A.Value), 0, NetText, 2);
		Target(FString(TEXT("help:")) + A.Perk, FVector4f(20, A.Y, 120, 15));
		Pm(A.Y, A.Id, A.Value > ei::lmp::AttrMin, A.Value < ei::lmp::AttrMax && ei::lmp::pointsLeft(Draft) >= 1);
	}
	D.Text(FVector4f(20, 210, 160, 15), LmpLine("string lmp_points_left", TEXT("Balance")), 0, NetText);
	D.Text(FVector4f(20, 210, 110, 15), FString::FromInt(ei::lmp::pointsLeft(Draft)), 0, NetText, 2);
	Target(TEXT("help:points"), FVector4f(20, 210, 160, 15));
	const int32 Tall = FMath::RoundToInt(Draft.height * 100.0f);
	D.Text(FVector4f(20, 240, 120, 15), LmpLine("string lmp_pers_tall", TEXT("Height")), 0, NetText);
	D.Text(FVector4f(20, 240, 110, 15), FString::FromInt(Tall), 0, NetText, 2);
	Target(TEXT("help:tall"), FVector4f(20, 240, 120, 15));
	Pm(240, TEXT("height"), Tall >= 1, Tall <= 99);
	// The voices.
	D.Text(FVector4f(10, 305, 180, 15), LmpLine("string lmp_voices", TEXT("Select voice")), 0, FLinearColor::White, 1);
	const FString VoiceLabel = LmpLine(bFemale ? "string lmp_female_voice" : "string lmp_male_voice", TEXT("Voice:"));
	for (int32 I = 0; I < CharVoiceRows; ++I)
	{
		const int32 K = VoiceTop + I;
		if (!CharVoices.IsValidIndex(K)) break;
		if (K == VoiceIndex) D.Fill(FVector4f(15, 325 + 15 * I, 165, 15), CharSelectBar);
		D.Text(FVector4f(20, 325 + 15 * I, 155, 15), FString::Printf(TEXT("%s %d"), *VoiceLabel, K + 1), 0, NetText);
		Target(FString::Printf(TEXT("char:voice:%d"), K), FVector4f(10, 325 + 15 * I, 170, 15));
	}
	VBar(FVector4f(10, 325, 180, 165), VoiceTop, CharVoices.Num() - CharVoiceRows, TEXT("char:voices"));
	Target(TEXT("char:turnleft"), FVector4f(300, 470, 30, 30));
	Target(TEXT("char:turnright"), FVector4f(470, 470, 30, 30));
	DrawCharFigure(400.0f, FVector4f(200, 100, 400, 400));
	Icons(CharName.TrimStartAndEnd().IsEmpty() || ei::lmp::pointsLeft(Draft) != 0);
	// _draw_help.
	if (Hover.StartsWith(TEXT("help:points"))) CharHelp(LmpLine("string lmp_points_left", TEXT("Balance")), LmpDesc("string lmp_points_left_desc"));
	else if (Hover.StartsWith(TEXT("help:tall"))) CharHelp(LmpLine("string lmp_pers_tall", TEXT("Height")), LmpDesc("string lmp_pers_tall_desc"));
	else if (Hover.StartsWith(TEXT("help:"))) {const auto Pair = PerkPair(Hover.RightChop(5));CharHelp(Pair.Key, Pair.Value);}
	else if (Hover.StartsWith(TEXT("char:voice:"))) CharHelp(LmpLine("string lmp_select_voice", TEXT("Select voice")), LmpDesc("string lmp_select_voice_desc"));
}
else
{
	// _draw_kit: 3 equipment and skills; 4 View has the same widgets on a saved character, no pieces to pick.
	FSlateDrawElement::MakeBox(Out, Layer, D.Px(0, 0, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor::Black);
	Backdrop({0.0f, 200.0f, 400.0f, 600.0f});
	Divider(400);
	for (int32 I = 0; I < 8; ++I)
	{
		if (I < 4) Sheet(SlotsBrush, I * 100, 0, 100, 100, 14, 14, 114, 114, FColor::White, 1);
		else Sheet(SlotsBrush, I * 100, 0, 100, 100, 142, 14, 242, 114, FColor::White, 1);
		Sheet(SlotsBrush, I * 100, 500, 100, 100, 14, 142, 114, 242, FColor::White, 1);
	}
	for (const FKitView& V : KitViews)
	{
		Target(TEXT("kit:") + V.Kind + TEXT(":") + V.Item, V.Cell);
		if (V.Brush.GetResourceObject())
		{
			if (V.Kind == TEXT("spell"))
			{
				const FColor SpellTint = V.bDim ? FColor(140, 140, 140) : FColor::White;
				D.Sprite(V.Brush, FVector4f(V.Cell.X + 15, V.Cell.Y + 15, V.Cell.Z - 30, V.Cell.W - 30), FullUv, SpellTint, 2);
				// SpellSlots.draw_runes: the installed runes over the picture, the camp's ring in the original layout.
				if (CharData && CharData->IsOpen() && CharData->Game().db && RuneMarksBrush.GetResourceObject())
				{
					const std::vector<int> Runes = ei::spells::runeIndices(*CharData->Game().db, TCHAR_TO_UTF8(*V.Item));
					const bool bRing = EIOptions::Get("original_rune_layout") != 0;
					const ei::hud::Rect Inner{V.Cell.X + 15, V.Cell.Y + 15, V.Cell.Z - 30, V.Cell.W - 30};
					std::vector<ei::hud::Rect> Cells = ei::hud::runeRects(Inner, int(Runes.size()), false);
					// SpellSlots.camp_rune_rects: the original camp item renderer's ring round the whole cell.
					if (bRing) Cells = ei::hud::campRuneRects({V.Cell.X, V.Cell.Y, V.Cell.Z, V.Cell.W});
					for (size_t K = 0; K < Runes.size() && K < Cells.size(); ++K)
					{
						if (Runes[K] < 0 || Runes[K] >= 28) continue;
						const float Glyph[4] = {float(Runes[K] % 8) * 32.0f, float(Runes[K] / 8) * 32.0f, float(Runes[K] % 8 + 1) * 32.0f, float(Runes[K] / 8 + 1) * 32.0f};
						D.Sprite(RuneMarksBrush, FVector4f(Cells[K].x, Cells[K].y, Cells[K].w, Cells[K].h), Glyph, SpellTint, 3);
					}
				}
			}
			else
				FSlateDrawElement::MakeBox(Out, Layer + 2, D.Px(V.Pixels.x, V.Pixels.y, V.Pixels.w, V.Pixels.h), &V.Brush, AEIPortraits::SlateEffect);
		}
		const FString& Picked = V.Kind == TEXT("weapon") ? PickWeapon : V.Kind == TEXT("belt") ? PickBelt : PickSpell;
		if (CharMode == 3 && Picked == V.Item) PickFrame(V.Cell);
	}
	NamePlate();
	const FString KitName = UTF8_TO_TCHAR(ei::lmp::fullName(Draft.name, Draft.clan).c_str());
	D.Text(FVector4f(0, 127, 200, 16), KitName, 1, FLinearColor::White, 1);
	float RowY = 165.0f;
	for (const ei::camp::HeroRow& R : KitRows)
	{
		const FLinearColor Col = R.red ? FLinearColor(1, 0, 0) : NetText;
		D.Text(FVector4f(20, RowY, 160, 15), UTF8_TO_TCHAR(R.label.c_str()), 0, Col);
		D.Text(FVector4f(20, RowY, 160, 15), UTF8_TO_TCHAR(R.value.c_str()), 0, Col, 2);
		// A row with help shows it under the pointer (GitHub #157; before, these rows had no target).
		if (!R.helpTitle.empty()) Target(FString::Printf(TEXT("kitrow:%d"), int32(&R - KitRows.data())), FVector4f(20, RowY, 160, 15));
		RowY += 15.0f;
	}
	const int32 Xp = int32(Draft.exp), Spent = int32(KitCopy.exp) - Xp;
	D.Text(FVector4f(0, 410, 200, 20), FString::Printf(TEXT("%s %d"), *LmpLine("string camp_current_exp", TEXT("Experience:")), Xp), 1, FLinearColor::White, 1);
	D.Text(FVector4f(0, 430, 200, 20), LmpLine("string camp_level_up", TEXT("")), 1, FLinearColor::White, 1);
	D.Text(FVector4f(0, 450, 200, 20), Spent == 0 ? FString(TEXT("0")) : FString::Printf(TEXT("%+d"), -Spent), 1, FLinearColor::White, 1);
	// _draw_skills: the headings, each row's name, a skill's level and the price on its plate.
	const auto CampWord = [&](const char* Key, const TCHAR* Fallback) {return LmpLine(Key, Fallback);};
	D.Text(FVector4f(200, 110, 200, 15), CampWord("string skills", TEXT("Skills")), 0, FLinearColor::White, 1);
	D.Text(FVector4f(200, 305, 200, 15), CampWord("string perks", TEXT("Known Abilities")), 0, FLinearColor::White, 1);
	D.Text(FVector4f(400, 110, 200, 15), CampWord("string perks_av", TEXT("Available Abilities")), 0, FLinearColor::White, 1);
	for (int32 I = 0; I < int32(KitSkills.lines.size()); ++I)
	{
		const ei::camp::SkillLine& L = KitSkills.lines[size_t(I)];
		const FVector4f Rr(L.rect.x, L.rect.y, L.rect.w, L.rect.h);
		D.Text(Rr, KitLabels.IsValidIndex(I) ? KitLabels[I] : FString(), 0, NetText);
		if (L.kind == ei::camp::SkillLine::Skill) D.Text(FVector4f(Rr.X - 40, Rr.Y, Rr.Z, Rr.W), FString::FromInt(L.level), 0, NetText, 2);
		// A known family's plate is its next rank's price, as in the camp's skills (GitHub #158).
		if (L.plate)
		{
			const float PlateX = L.kind == ei::camp::SkillLine::Available ? 550.0f : 350.0f;
			Sheet(CampInfoBrush, PlateX, L.rect.y, 40, 15, 124, 138, 164, 153, FColor::White, 2);
			D.Text(Rr, UTF8_TO_TCHAR(ei::training::costText(L.cost).c_str()), 0, L.affordable ? NetText : CharDim, 2);
		}
		Target(FString::Printf(TEXT("kit:line:%d"), I), FVector4f(L.hit.x, L.hit.y, L.hit.w, L.hit.h));
	}
	for (const ei::camp::SkillArrow& A : KitSkills.arrows)
	{
		Sheet(CampInfoBrush, A.dest.x, A.dest.y, A.dest.w, A.dest.h, A.uv.x, A.uv.y, A.uv.x + A.uv.w, A.uv.y + A.uv.h, FColor::White, 2);
		Target(FString::Printf(TEXT("kit:arrow:%d:%d"), A.known ? 1 : 0, A.dir), FVector4f(A.dest.x, A.dest.y, A.dest.w, A.dest.h));
	}
	Icons(false);
	// _draw_help / _draw_item_help: an attribute row's or a skills row's perk text, an item's camp text.
	if (Hover.StartsWith(TEXT("kitrow:")))
	{
		const int32 I = FCString::Atoi(*Hover.RightChop(7));
		if (I >= 0 && size_t(I) < KitRows.size())
			CharHelp(UTF8_TO_TCHAR(KitRows[size_t(I)].helpTitle.c_str()), UTF8_TO_TCHAR(KitRows[size_t(I)].helpText.c_str()));
	}
	else if (Hover.StartsWith(TEXT("kit:line:")))
	{
		const int32 I = FCString::Atoi(*Hover.RightChop(9));
		if (KitSkills.lines.size() > size_t(FMath::Max(I, 0)))
		{
			const ei::camp::SkillLine& L = KitSkills.lines[size_t(I)];
			const FString Code = UTF8_TO_TCHAR((L.kind == ei::camp::SkillLine::Skill ? L.code : ei::training::family(L.code) + "0").c_str());
			const auto Pair = PerkPair(Code);
			CharHelp(Pair.Key, Pair.Value);
		}
	}
	else if (Hover.StartsWith(TEXT("kit:")) && CharData && CharData->IsOpen())
	{
		FString Rest = Hover.RightChop(4), Kind, Item;
		if (Rest.Split(TEXT(":"), &Kind, &Item))
		{
			const std::string Id = TCHAR_TO_UTF8(*(Kind == TEXT("spell") ? TEXT("spell:") + Item : Item));
			const ei::play::ItemText Info = ei::play::itemText(CharData->Game(), Id, ei::camp::wearOf(Id));
			D.Block(FVector4f(615, 110, 170, 30), UTF8_TO_TCHAR(Info.name.c_str()), 0, FLinearColor::White, 2, 1);
			float Y = 140.0f;
			for (const std::string& Line : Info.rows)
			{
				D.Text(FVector4f(615, Y, 170, 15), UTF8_TO_TCHAR(Line.c_str()), 0, NetText);
				Y += D.LineH(0);
			}
			Y += D.LineH(0) * 0.5f;
			D.Block(FVector4f(615, Y, 170, 420.0f - Y), UTF8_TO_TCHAR(Info.desc.c_str()), 0, NetText, 99, 1);
		}
	}
}
// TipLayer: the screen's tips (tip 40100..) at the pointer, over everything.
{
	const int32 TipId = CharTipId();
	const FString TipText = TipId >= 0 && CharData && CharData->IsOpen() ? FString(UTF8_TO_TCHAR(CharData->Game().text("tip " + std::to_string(TipId)).c_str())).TrimStartAndEnd() : FString();
	EITip::Update(CharTip, CharPointer * F.k + FVector2f(F.x(0.0f), F.y(0.0f)), TipText);
	const auto TipPx = [&](float X, float Y, float W, float H) {return D.Px(X, Y, W, H);};
	EITip::Paint(Out, Layer + 7, TipPx, Size, CharTip);
}

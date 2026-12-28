' MOD LOADER FUNCTIONS. Not in the original binary. The Mods screen: the list on the left, the
' chosen mod on the right, the bar at the bottom. Made of the game's own gadgets, in the look of
' the Options screen. Data and orders: ModsState.bmx. Badge: ModsBadge.bmx. Words: ModsTexts.bmx.
' It shows updates and says how to put them in; nothing is downloaded or installed here.
'!Global g_modsmenu_screen:TScreen
'!Global g_modsmenu_table:TTable
'!Global g_modsmenu_panitem:TPanel
'!Global g_modsmenu_lblver:TLabel
'!Global g_modsmenu_lbldesc:TLabel
'!Global g_modsmenu_lblnote:TLabel
'!Global g_modsmenu_lblhint:TLabel
'!Global g_modsmenu_lblstep:TLabel[]
'!Global g_modsmenu_lblstatus:TLabel
'!Global g_modsmenu_btnflip:TButton
'!Global g_modsmenu_btnget:TButton
'!Global g_modsmenu_btnfolder:TButton
'!Global g_modsmenu_btncheck:TButton
'!Global g_modsmenu_btnrestart:TButton
'!Global g_modsmenu_btnup:TButton
'!Global g_modsmenu_btndown:TButton
'!Global g_modsmenu_wheel:Int
	Function ModsMenuCreateScreen:Int()
		Local bw:Int = g_screen_int21
		Local bh:Int = g_screen_int22
		Local s:TScreen = TScreen.CreateScreen("modsmenu", Null, Null, ModsMenuUpdate)
		g_modsmenu_screen = s
		s.AddGadget(TButton.CreateButton("pan_title", ModsMenuText("title"), 0, 0, bw, 60, 0, 4, "FFFFFF", "FFFFFF", Null, Null, 1.0, 0, ""))

		' the list
		s.AddGadget(TPanel.CreatePanel("modsmenu_panlist", ModsMenuText("list"), 10, 70, 460, 30, "FFFFFF", "FFFFFF", 3, 0.8, 2, bh - 170, 0))
		g_modsmenu_table = TTable.CreateTable("modsmenu_table", 10, 100, 14, 27, 1, 3, "00FF00", 1.0, 1, Null)
		g_modsmenu_table.AddColumn(26, "", "000000", "EEEEEE", 1)
		g_modsmenu_table.AddColumn(244, ModsMenuText("col_mod"), "000000", "EEEEEE", 0)
		g_modsmenu_table.AddColumn(113, "", "000000", "DDDDDD", 1)
		g_modsmenu_table.AddColumn(74, ModsMenuText("col_on"), "000000", "DDDDDD", 1)
		g_modsmenu_table.fHit = ModsMenuHitTable
		s.AddGadget(g_modsmenu_table)
		g_modsmenu_btnup = TButton.CreateButton("modsmenu_up", "", 408, 73, 28, 24, 1, 2, "FFFFFF", "FFFFFF", g_combo_img1, ModsMenuUp, 1.0, 1, "")
		g_modsmenu_btndown = TButton.CreateButton("modsmenu_down", "", 438, 73, 28, 24, 1, 2, "FFFFFF", "FFFFFF", g_combo_img2, ModsMenuDown, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btnup)
		s.AddGadget(g_modsmenu_btndown)

		' the chosen mod
		Local x:Int = 480
		Local w:Int = 310
		g_modsmenu_panitem = TPanel.CreatePanel("modsmenu_panitem", "", x, 70, w, 30, "FFFFFF", "FFFFFF", 3, 0.8, 2, bh - 170, 0)
		s.AddGadget(g_modsmenu_panitem)
		x :+ 10
		w :- 20
		g_modsmenu_lblver = ModsMenuLabel("modsmenu_ver", x, 108, 190, 30, 0)
		g_modsmenu_btnflip = TButton.CreateButton("modsmenu_flip", "", x + w - 95, 108, 95, 30, 1, 3, "FFFFFF", "FFFFFF", Null, ModsMenuHitFlip, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btnflip)
		g_modsmenu_lbldesc = ModsMenuLabel("modsmenu_desc", x, 146, w, 75, 1)
		g_modsmenu_lblnote = ModsMenuLabel("modsmenu_note", x, 226, w, 50, 1)
		g_modsmenu_btnget = TButton.CreateButton("modsmenu_get", ModsMenuText("get"), x, 284, w, 50, 1, 4, "00FF00", "FFFFFF", Null, ModsMenuHitGet, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btnget)
		g_modsmenu_lblstep = New TLabel[6]
		For Local i:Int = 0 To 5
			g_modsmenu_lblstep[i] = ModsMenuLabel("modsmenu_step" + i, x, 340 + i * 27, w, 27, 0)
		Next
		g_modsmenu_lblhint = ModsMenuLabel("modsmenu_hint", x, 402, w, 56, 1)
		g_modsmenu_btnfolder = TButton.CreateButton("modsmenu_folder", ModsMenuText("folder"), x, bh - 118, w, 38, 1, 3, "FFFFFF", "FFFFFF", Null, ModsMenuHitFolder, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btnfolder)

		' the bar
		s.AddGadget(TPanel.CreatePanel("navpanel", "", 0, bh - 60, bw, 60, "FFFFFF", "FFFFFF", 3, 1.0, 0, 0, 0))
		s.AddGadget(TButton.CreateButton("modsmenu_back", "", 10, bh - 50, 120, 40, 1, 2, "FFFFFF", "FFFFFF", g_object867, ModsMenuHitBack, 1.0, 1, ""))
		g_modsmenu_btncheck = TButton.CreateButton("modsmenu_check", ModsMenuText("check"), 140, bh - 50, 190, 40, 1, 3, "FFFFFF", "FFFFFF", Null, ModsMenuHitCheck, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btncheck)
		g_modsmenu_lblstatus = ModsMenuLabel("modsmenu_status", 340, bh - 50, 200, 40, 1)
		g_modsmenu_btnrestart = TButton.CreateButton("modsmenu_restart", ModsMenuText("restart"), 550, bh - 50, 240, 40, 1, 4, "00FF00", "FFFFFF", Null, ModsMenuHitRestart, 1.0, 1, "")
		s.AddGadget(g_modsmenu_btnrestart)
		Return 1
	End Function
	Function ModsMenuLabel:TLabel(name:String, x:Int, y:Int, w:Int, h:Int, align:Int)
		' words straight on the light panel, black like the list
		Local lb:TLabel = TLabel.CreateLabel(name, "", x, y, w, h, 3, "FFFFFF", "000000", 1.0, 10, 0, 0, align, Null, 1, 0, 0, 0, "", 0)
		g_modsmenu_screen.AddGadget(lb)
		Return lb
	End Function
	Function ModsMenuFit:String(s:String, w:Int)
		' one line: cut to the width, with three dots
		g_modsmenu_lbldesc.SetFontSize(3)
		If TextWidth(s) <= w Then Return s
		While s.length > 1 And TextWidth(s + "...") > w
			s = s[..s.length - 1]
		Wend
		Return Trim(s) + "..."
	End Function
	Function ModsMenuFold:String(s:String, w:Int, most:Int)
		' a few lines: words are taken away until it fits
		g_modsmenu_lbldesc.SetFontSize(3)
		s = Trim(s)
		Local cut:String = s
		Repeat
			Local n:Int = 1
			Local ln:String = ""
			For Local p:String = EachIn cut.Split(" ")
				If ln <> "" And TextWidth(ln + p) > w - 12
					n :+ 1
					ln = ""
				EndIf
				ln :+ p + " "
			Next
			If n <= most Then Return cut
			s = s[..s.length - 1]
			Local q:Int = s.FindLast(" ")
			If q > 0 Then s = s[..q]
			cut = Trim(s) + "..."
		Until s.length < 2
		Return cut
	End Function
	Function ModsMenuVersion:String(i:Int, n:Int)
		' cell n (3 installed, 4 available) as a version, without a leading v
		Local s:String = ModsMenuUtf8(ModsMenuField(i, n))
		If s.length > 1 And s[0] = 118 And s[1] >= 48 And s[1] <= 57 Then Return s[1..]
		Return s
	End Function
	Function ModsMenuBad:Int(i:Int)
		' left out, or its new file did not work: behind the colon the launcher says why, ready to read
		Local st:String = ModsMenuField(i, 7)
		Return ModsMenuWaits(i) = 0 And (st.StartsWith("left out:") Or st.StartsWith("failed:"))
	End Function
	Function ModsMenuNote:String(i:Int)
		' the one line about the chosen mod that matters most now
		Local st:String = ModsMenuUtf8(ModsMenuField(i, 7))
		If ModsMenuWaits(i)
			If ModsMenuWanted(i) = "off" Then Return ModsMenuText("will_off")
			Return ModsMenuText("will_on")
		EndIf
		If ModsMenuBad(i) Then Return Trim(st[st.Find(":") + 1..])
		If ModsMenuField(i, 4) <> "" And ModsMenuField(i, 9) <> "" Then Return ModsMenuText("new").Replace("$text", ModsMenuUtf8(ModsMenuField(i, 9)))
		Return ""
	End Function
	Function ModsMenuSay:Int(g:TGadget, s:String)
		' sets a text, only when it changed (SetText measures and folds every time); no text, no gadget
		g.hidden = (s = "")
		If g.txt <> s Then g.SetText(s, "", -1, -1)
	End Function
	Function ModsMenuShowItem:Int()
		Local i:Int = g_modsmenu_sel
		Local upd:Int = ModsMenuField(i, 4) <> ""
		Local w:Int = Int(g_modsmenu_lbldesc.w)
		g_modsmenu_panitem.SetText(ModsMenuFit(ModsMenuUtf8(ModsMenuField(i, 2)), w - 10), "", -1, -1)

		Local v:String = ModsMenuVersion(i, 3)
		If upd And g_modsmenu_have
			If v <> "" Then v :+ " > "
			v :+ ModsMenuVersion(i, 4)
		EndIf
		ModsMenuSay(g_modsmenu_lblver, ModsMenuFit(v, 175))
		' what is wrong with a mod stands in the place of its description, with room for more lines
		Local bad:Int = ModsMenuBad(i)
		Local about:String = ModsMenuUtf8(ModsMenuField(i, 8))
		If bad Then about = ""
		g_modsmenu_lblnote.y = 226 - bad * 80
		g_modsmenu_lblnote.desy = g_modsmenu_lblnote.y
		g_modsmenu_lblnote.h = 50 + bad * 80
		ModsMenuSay(g_modsmenu_lbldesc, ModsMenuFold(about, w, 3))
		ModsMenuSay(g_modsmenu_lblnote, ModsMenuFold(ModsMenuNote(i), w, 2 + bad * 3))

		Local f:String = ModsMenuText("turn_off")
		If ModsMenuWanted(i) = "off" Then f = ModsMenuText("turn_on")
		Local ldr:Int = ModsMenuField(i, 0) = "loader"
		If i = 0 Or ldr Then f = ""
		ModsMenuSay(g_modsmenu_btnflip, f)

		g_modsmenu_btnget.hidden = 1
		If upd And ModsMenuField(i, 10).StartsWith("https://") Then g_modsmenu_btnget.hidden = 0
		Local steps:String[] = ["step1", "step2", "step3", "step4", "step5", ""]
		If ldr Then steps = ["step1", "step2", "loader3", "loader4", "loader5", "loader6"]
		For Local k:Int = 0 To 5
			If upd = 0 Then steps[k] = ""
			ModsMenuSay(g_modsmenu_lblstep[k], ModsMenuText(steps[k]))
		Next
		Local hint:String = ModsMenuText("hint")
		If upd Then hint = ""
		ModsMenuSay(g_modsmenu_lblhint, hint)
		g_modsmenu_btnfolder.hidden = upd And ldr
	End Function
	Function ModsMenuStatus:String()
		' the few words in the bar
		If g_modsmenu_zips = 1 Then Return ModsMenuText("status_zip1")
		If g_modsmenu_zips > 1 Then Return ModsMenuText("status_zipn").Replace("$n", String(g_modsmenu_zips))
		If g_modsmenu_have = 0 Or g_modsmenu_check = "off" Or ModsMenuBusy() Then Return ""
		Local c:Int = ModsMenuUpdates()
		If c = 1 Then Return ModsMenuText("status_1")
		If c > 1 Then Return ModsMenuText("status_n").Replace("$n", String(c))
		If g_modsmenu_noanswer Or g_modsmenu_check = "failed" Then Return ModsMenuText("status_failed")
		If g_modsmenu_checktime <> "0" Then Return ModsMenuText("status_ok")
		Return ""
	End Function
	Function ModsMenuRefresh:Int()
		' the list, the bar and the chosen mod, from what ModsState.bmx holds
		Local t:TTable = g_modsmenu_table
		If t = Null Then Return 0
		Local off:Int = t.itemoffset
		Local act:Int = t.activated
		t.ClearItems()
		For Local i:Int = 1 To g_modsmenu_n
			Local st:String = ModsMenuField(i, 7)
			Local ver:String = ModsMenuVersion(i, 3)
			Local col:String = "000000"
			Local want:String = ModsMenuText("on")
			If ModsMenuWanted(i) = "off"
				want = ModsMenuText("off")
				col = "606060"
			EndIf
			If ModsMenuField(i, 0) = "loader" Then want = ""
			If ModsMenuField(i, 4) <> ""
				ver = ModsMenuText("row_update")
			ElseIf st.StartsWith("left out")
				ver = ModsMenuText("row_broken")
				col = "900000"
			ElseIf st = "updated"
				ver = ModsMenuText("row_updated")
			ElseIf st = "added"
				ver = ModsMenuText("row_added")
			EndIf
			t.AddItem(["", ModsMenuFit(ModsMenuUtf8(ModsMenuField(i, 2)), 236), ModsMenuFit(ver, 107), want], col, "")
			If ModsMenuField(i, 4) <> "" Then t.SetItemIcons(i, [g_modsmenu_imgdot])
		Next
		If g_modsmenu_sel < 1 Or g_modsmenu_sel > g_modsmenu_n Then g_modsmenu_sel = Min(1, g_modsmenu_n)
		t.activated = 0
		If act And g_modsmenu_n > 0 Then t.activated = 1
		ModsMenuScrollTo(off)
		If t.activated Then ModsMenuInView()

		Local few:Int = g_modsmenu_n <= t.numdisplayitems
		g_modsmenu_btnup.hidden = few
		g_modsmenu_btndown.hidden = few

		' one big green button: Restart game as soon as something waits for it, else Get update
		g_modsmenu_btnrestart.hidden = 1
		g_modsmenu_btnget.colour = "00FF00"
		If ModsMenuPending() > 0 Or g_modsmenu_zips > 0
			g_modsmenu_btnrestart.hidden = 0
			g_modsmenu_btnget.colour = "FFFFFF"
		EndIf
		Local b:String = ModsMenuText("check")
		If ModsMenuBusy() Then b = ModsMenuText("checking")
		If g_modsmenu_have = 0 Or g_modsmenu_check = "off" Then b = ""
		ModsMenuSay(g_modsmenu_btncheck, b)
		ModsMenuSay(g_modsmenu_lblstatus, ModsMenuStatus())
		ModsMenuShowItem()
		If g_curscreen = g_modsmenu_screen And g_activegadget <> Null
			If g_activegadget.hidden Then TScreen.SetActiveGadget("modsmenu_table")
		EndIf
	End Function
	Function ModsMenuScrollTo:Int(off:Int)
		' moves the list; the chosen row stays the chosen one
		Local t:TTable = g_modsmenu_table
		Local most:Int = Max(0, g_modsmenu_n - t.numdisplayitems)
		off = Max(0, Min(off, most))
		t.itemoffset = off
		t.selecteditem = g_modsmenu_sel - off
		g_modsmenu_btnup.alph = 1.0
		If off = 0 Then g_modsmenu_btnup.alph = 0.4
		g_modsmenu_btndown.alph = 1.0
		If off = most Then g_modsmenu_btndown.alph = 0.4
	End Function
	Function ModsMenuInView:Int()
		' scrolls just enough to see the chosen row
		Local t:TTable = g_modsmenu_table
		If g_modsmenu_sel - t.itemoffset < 1 Then ModsMenuScrollTo(g_modsmenu_sel - 1)
		If g_modsmenu_sel - t.itemoffset > t.numdisplayitems Then ModsMenuScrollTo(g_modsmenu_sel - t.numdisplayitems)
	End Function
	Function ModsMenuUpdate:Int()
		' the screen's update, every frame
		Local t:TTable = g_modsmenu_table
		If ModsMenuPoll(0) Then ModsMenuRefresh()
		Local z:Int = MouseZ()
		If z <> g_modsmenu_wheel And t.activated = 0 Then ModsMenuScrollTo(t.itemoffset - (z - g_modsmenu_wheel) * 2)
		g_modsmenu_wheel = z
		If t.activated And t.selecteditem + t.itemoffset <> g_modsmenu_sel
			g_modsmenu_sel = t.selecteditem + t.itemoffset
			ModsMenuShowItem()
			ModsMenuScrollTo(t.itemoffset)
		EndIf
	End Function
	Function ModsMenuHitTable:Int()
		' mouse: one click chooses the row under it. Keys and pad: as in every table of the game,
		' the button goes into the list, up and down move, the button goes out again.
		Local t:TTable = g_modsmenu_table
		If g_modsmenu_n = 0 Then Return 0
		If g_screen_int03
			Local rel:Int = Int(g_screen_float04 - g_screen_float02 - t.y)
			Local row:Int = rel / (t.ih + g_table_pad)
			If rel < 0 Or row < 1 Or row > t.GetNoofDisplayItems() Then Return 0
			g_modsmenu_sel = row + t.itemoffset
			t.selecteditem = row
			ModsMenuShowItem()
		Else
			ModsMenuInView()
			t.activated = 1
		EndIf
	End Function
	Function ModsMenuUp:Int()
		ModsMenuScrollTo(g_modsmenu_table.itemoffset - 5)
	End Function
	Function ModsMenuDown:Int()
		ModsMenuScrollTo(g_modsmenu_table.itemoffset + 5)
	End Function
	Function ModsMenuHitFlip:Int()
		If ModsMenuFlip(g_modsmenu_sel) = 0 Then TScreen.DoMessage(ModsMenuText("error"), 0, 0)
		ModsMenuRefresh()
	End Function
	Function ModsMenuHitGet:Int()
		' as the game's own web buttons do it; a full screen game goes to the taskbar and comes back
		OpenURL(ModsMenuField(g_modsmenu_sel, 10))
		FlushAllInput()
	End Function
	Function ModsMenuHitFolder:Int()
		' AppDir is Mods\core, the Mods folder is above it
		OpenURL(ExtractDir(AppDir))
		FlushAllInput()
	End Function
	Function ModsMenuHitCheck:Int()
		If ModsMenuBusy() Then Return 0
		g_modsmenu_noanswer = 0
		g_modsmenu_askraw = g_modsmenu_raw
		g_modsmenu_asked = MilliSecs()
		If ModsMenuOrder("check") = 0
			g_modsmenu_asked = 0
			g_modsmenu_noanswer = 1
		EndIf
		ModsMenuRefresh()
	End Function
	Function ModsMenuHitRestart:Int()
		' the loader sees the game end, does what mods_request.txt says and starts it again
		If ModsMenuOrder("restart")
			End
		EndIf
		TScreen.DoMessage(ModsMenuText("error"), 0, 0)
		TScreen.SetActiveGadget("modsmenu_restart")
	End Function
	Function ModsMenuHitBack:Int()
		TScreen.SetActive("mainmenu", "mainmenu_mods")
	End Function
	Function ModsMenuOpen:Int()
		' the main menu's Mods button; the first mod with an update is chosen
		TScreenMessage.ClearAll(1)
		ModsMenuPoll(1)
		If ModsMenuField(g_modsmenu_sel, 4) = ""
			For Local i:Int = g_modsmenu_n To 1 Step -1
				If ModsMenuField(i, 4) <> "" Then g_modsmenu_sel = i
			Next
		EndIf
		If g_modsmenu_sel = 0 Then g_modsmenu_sel = Min(2, g_modsmenu_n)
		g_modsmenu_table.activated = 0
		ModsMenuRefresh()
		ModsMenuInView()
		g_modsmenu_wheel = MouseZ()
		Local f:String = "modsmenu_table"
		If g_modsmenu_btnget.hidden = 0 Then f = "modsmenu_get"
		If g_modsmenu_btnrestart.hidden = 0 Then f = "modsmenu_restart"
		TScreen.SetActive("modsmenu", f)
	End Function

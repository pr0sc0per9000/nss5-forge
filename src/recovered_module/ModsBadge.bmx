' MOD LOADER FUNCTIONS. Not in the original binary. The red badge on the main menu's Mods
' button: the number of updates, like on a phone. No update, no badge. The badge and the dot
' in the list are drawn here in code with a smooth edge, there is no picture file.
'!Global g_modsmenu_badge:TLabel
'!Global g_modsmenu_badgetop:TLabel
'!Global g_modsmenu_imground:TImage
'!Global g_modsmenu_imgwide:TImage
'!Global g_modsmenu_imgdot:TImage
	Function ModsMenuBlob:TImage(w:Int, h:Int)
		' a red shape with round ends; the edge is measured on 8 x 8 points a pixel
		Local pm:TPixmap = CreatePixmap(w, h, 6, 4)
		Local r:Float = h / 2.0
		For Local y:Int = 0 Until h
			For Local x:Int = 0 Until w
				Local hits:Int = 0
				For Local j:Int = 0 To 7
					For Local i:Int = 0 To 7
						Local px:Float = x + (i + 0.5) / 8.0
						Local py:Float = y + (j + 0.5) / 8.0
						Local cx:Float = px
						If cx < r Then cx = r
						If cx > w - r Then cx = w - r
						If (px - cx) * (px - cx) + (py - r) * (py - r) <= (r - 0.25) * (r - 0.25) Then hits :+ 1
					Next
				Next
				pm.WritePixel(x, y, PackARGB(255, 40, 40, hits * 255 / 64))
			Next
		Next
		Return LoadImage(pm, -1)
	End Function
	Function ModsMenuMakeBadge:Int()
		' called from TScreen_MainMenu.CreateScreen
		If Not g_modsmenu_imground
			g_modsmenu_imground = ModsMenuBlob(26, 26)
			g_modsmenu_imgwide = ModsMenuBlob(36, 26)
			g_modsmenu_imgdot = ModsMenuBlob(12, 12)
			MidHandleImage(g_modsmenu_imgdot)
		EndIf
		g_modsmenu_badge = TLabel.CreateLabel("mainmenu_modsbadge", "", 0, 0, 26, 26, 3, "FFFFFF", "FFFFFF", 1.0, 10, 0, 0, 1, Null, 1, 0, 0, 0, "", 0)
		g_modsmenu_badgetop = TLabel.CreateLabel("mainmenu_modsbadgetop", "", 0, 0, 26, 26, 3, "FFFFFF", "FFFFFF", 1.0, 10, 0, 0, 1, Null, 1, 0, 0, 0, "", 0)
		g_modsmenu_badge.hidden = 1
		g_mainmenu_screen.AddGadget(g_modsmenu_badge)
		ModsMenuPoll(1)
		ModsMenuPlaceBadge()
	End Function
	Function ModsMenuPlaceBadge:Int()
		Local lb:TLabel = g_modsmenu_badge
		If lb = Null Or g_mainmenu_screen = Null Then Return 0
		lb.hidden = 1
		Local c:Int = ModsMenuUpdates()
		If c = 0 Then Return 0
		' the button's place is read every time: mods move and squeeze this menu
		Local b:TGadget = g_mainmenu_screen.GetGadgetByName("mainmenu_mods")
		If b = Null Or b.hidden Then Return 0
		If g_mainmenu_screen.gadgetlist.Last() <> lb
			g_mainmenu_screen.gadgetlist.Remove(lb)
			g_mainmenu_screen.gadgetlist.AddLast(lb)
		EndIf
		Local s:String = String(c)
		If c > 9 Then s = "9+"
		Local top:TLabel = g_modsmenu_badgetop
		For Local l:TLabel = EachIn [lb, top]
			If l.txt <> s
				l.image = g_modsmenu_imground
				If c > 9 Then l.image = g_modsmenu_imgwide
				l.w = ImageWidth(l.image)
				l.SetText(s, "", -1, -1)
			EndIf
			l.x = Int(b.x + b.w - l.w * 0.6)
			l.y = Int(b.y - 11)
			l.desx = l.x
			l.desy = l.y
			l.alph = 1.0
		Next
		' the green frame round the button chosen with the keys is drawn over every gadget; the
		' badge then comes once more on top of it, in the place of a tool tip (drawn last of all)
		lb.lbl_ToolTip = Null
		If g_activegadget = b And g_screen_int03 = 0 Then lb.lbl_ToolTip = top
		lb.hidden = 0
		Return c
	End Function
	Function ModsMenuTick:Int()
		' called from TScreen_MainMenu.Update, every frame: the badge comes by itself
		ModsMenuPoll(0)
		ModsMenuPlaceBadge()
	End Function

' MOD LOADER FUNCTIONS. Not in the original binary. The Mods screen's data: what the loader
' tells the game (mods_state.txt) and what the game asks of the loader (mods_request.txt).
' Both lie in Mods\core, the game's current folder. The game itself never uses the internet and
' never installs anything. Module-level functions, because the assembler drops new Type methods.
'
' mods_state.txt (tab separated, UTF-8, read as raw bytes so that a folder name goes back
' exactly as it came):
'   nss5-mods  1  serial
'   check      off|running|ok|failed   time of the last good check
'   zips       number of zips waiting in the Mods folder
'   item       kind id name installed available size on|off state description new page
' No such file: an old loader. The list is then one row, "Mod loader", with an update.
'
' g_modsmenu_cell holds the items, 11 cells each, in the order above; ModsMenuField reads one.
' g_modsmenu_want holds the on/off choices that wait for a restart: "|off<tab>id|on<tab>id|".
'!Global g_modsmenu_have:Int
'!Global g_modsmenu_raw:String
'!Global g_modsmenu_check:String
'!Global g_modsmenu_checktime:String
'!Global g_modsmenu_zips:Int
'!Global g_modsmenu_cell:String[]
'!Global g_modsmenu_n:Int
'!Global g_modsmenu_polled:Int
'!Global g_modsmenu_ftime:Int
'!Global g_modsmenu_fsize:Int
'!Global g_modsmenu_again:Int
'!Global g_modsmenu_want:String
'!Global g_modsmenu_sel:Int
'!Global g_modsmenu_asked:Int
'!Global g_modsmenu_askraw:String
'!Global g_modsmenu_runsince:Int
'!Global g_modsmenu_noanswer:Int
	Function ModsMenuRead:String(path:String)
		If FileType(path) <> 1 Then Return ""
		Local st:TStream = ReadFile(path)
		If st = Null Then Return ""
		Local n:Int = st.Size()
		Local s:String = ""
		If n > 0 And n < 1000000 Then s = st.ReadString(n)
		CloseFile(st)
		Return s
	End Function
	Function ModsMenuField:String(i:Int, n:Int)
		If i < 1 Or i > g_modsmenu_n Then Return ""
		Return g_modsmenu_cell[(i - 1) * 11 + n]
	End Function
	Function ModsMenuUtf8:String(s:String)
		' the file's bytes as text; anything that is not UTF-8 stays as it is
		Local out:String = ""
		Local i:Int = 0
		While i < s.length
			Local c:Int = s[i]
			Local more:Int = 0
			Local v:Int = c
			If c >= 194 And c < 224
				more = 1
				v = c & 31
			ElseIf c >= 224 And c < 240
				more = 2
				v = c & 15
			ElseIf c >= 240 And c < 245
				more = 3
				v = c & 7
			EndIf
			If i + more >= s.length Then more = 0
			For Local k:Int = 1 To more
				If (s[i + k] & 192) <> 128
					more = 0
					Exit
				EndIf
				v = (v Shl 6) | (s[i + k] & 63)
			Next
			If more = 0 Then v = c
			If v > 65535 Then v = 63
			out :+ Chr(v)
			i :+ more + 1
		Wend
		Return out
	End Function
	Function ModsMenuParse:Int(raw:String)
		Local keep:String = ModsMenuField(g_modsmenu_sel, 1)
		Local cells:String[] = New String[0]
		Local n:Int = 0
		g_modsmenu_check = ""
		g_modsmenu_checktime = "0"
		g_modsmenu_zips = 0
		For Local ln:String = EachIn raw.Replace("~r", "").Split("~n")
			Local p:String[] = ln.Split("~t")
			Select p[0]
				Case "check"
					If p.length > 1 Then g_modsmenu_check = p[1]
					If p.length > 2 Then g_modsmenu_checktime = p[2]
				Case "zips"
					If p.length > 1 Then g_modsmenu_zips = Int(p[1])
				Case "item"
					If p.length < 4 Then Continue
					n :+ 1
					cells = cells[..n * 11]
					For Local k:Int = 0 To 10
						cells[(n - 1) * 11 + k] = ""
						If k + 1 < p.length Then cells[(n - 1) * 11 + k] = Trim(p[k + 1])
					Next
			End Select
		Next
		If raw = ""
			n = 1
			Local v:String = Trim(ModsMenuRead("version.txt").Replace("~r", "").Split("~n")[0])
			cells = ["loader", "core", ModsMenuText("loader"), v, "new", "0", "on", "ok", "", "", "https://github.com/pr0sc0per9000/nss5-forge/releases/latest"]
		EndIf
		For Local i:Int = 0 Until n
			If g_modsmenu_check = "off" Then cells[i * 11 + 4] = ""
		Next
		g_modsmenu_cell = cells
		g_modsmenu_n = n
		g_modsmenu_sel = 0
		For Local i:Int = 1 To n
			If keep <> "" And ModsMenuField(i, 1) = keep Then g_modsmenu_sel = i
		Next
		Return n
	End Function
	Function ModsMenuPoll:Int(force:Int)
		' looks at the loader's file, at most once a second; 1 when something is new
		Local now:Int = MilliSecs()
		If force = 0 And g_modsmenu_polled <> 0 And now - g_modsmenu_polled < 1000 Then Return 0
		g_modsmenu_polled = now
		Local changed:Int = 0
		If g_modsmenu_n = 0
			ModsMenuParse("")
			changed = 1
		EndIf
		Local t:Int = FileTime("mods_state.txt")
		Local n:Int = FileSize("mods_state.txt")
		' the file's time counts whole seconds, so after a change it is read a few times more
		If t <> g_modsmenu_ftime Or n <> g_modsmenu_fsize
			g_modsmenu_ftime = t
			g_modsmenu_fsize = n
			g_modsmenu_again = 4
		EndIf
		If g_modsmenu_again > 0
			g_modsmenu_again :- 1
			Local raw:String = ModsMenuRead("mods_state.txt")
			If raw <> g_modsmenu_raw And raw.Contains("nss5-mods") And raw.Contains("~n")
				g_modsmenu_raw = raw
				g_modsmenu_have = 1
				g_modsmenu_runsince = now
				ModsMenuParse(raw)
				changed = 1
				If g_modsmenu_check = "ok" Then g_modsmenu_noanswer = 0
			EndIf
		EndIf
		' "Check for updates" was pressed: done when the loader has written its answer
		If g_modsmenu_asked <> 0
			If g_modsmenu_raw <> g_modsmenu_askraw
				If g_modsmenu_check <> "running"
					g_modsmenu_asked = 0
					changed = 1
				EndIf
			ElseIf now - g_modsmenu_asked > 10000
				g_modsmenu_asked = 0
				g_modsmenu_noanswer = 1
				ModsMenuOrder("")
				changed = 1
			EndIf
		EndIf
		If g_modsmenu_check = "running" And now - g_modsmenu_runsince > 180000
			g_modsmenu_check = "failed"
			g_modsmenu_asked = 0
			changed = 1
		EndIf
		' the choices that wait must be on the disk whenever the player quits
		If g_modsmenu_asked = 0 And ModsMenuPending() > 0 And FileType("mods_request.txt") <> 1 Then ModsMenuOrder("")
		Return changed
	End Function
	Function ModsMenuUpdates:Int()
		' the number in the red badge
		Local c:Int = 0
		For Local i:Int = 1 To g_modsmenu_n
			If ModsMenuField(i, 4) <> "" Then c :+ 1
		Next
		Return c
	End Function
	Function ModsMenuBusy:Int()
		Return g_modsmenu_asked <> 0 Or g_modsmenu_check = "running"
	End Function
	Function ModsMenuWanted:String(i:Int)
		' "on" or "off", as the player wants it
		Local id:String = ModsMenuField(i, 1)
		If g_modsmenu_want.Contains("|on~t" + id + "|") Then Return "on"
		If g_modsmenu_want.Contains("|off~t" + id + "|") Then Return "off"
		If ModsMenuField(i, 6) = "off" Then Return "off"
		Return "on"
	End Function
	Function ModsMenuWaits:Int(i:Int)
		' 1 when this row differs from the running game
		Local cur:String = "on"
		If ModsMenuField(i, 6) = "off" Then cur = "off"
		Return ModsMenuWanted(i) <> cur
	End Function
	Function ModsMenuPending:Int()
		Local c:Int = 0
		If g_modsmenu_want.length < 2 Then Return 0
		For Local i:Int = 1 To g_modsmenu_n
			c :+ ModsMenuWaits(i)
		Next
		Return c
	End Function
	Function ModsMenuFlip:Int(i:Int)
		' turns a mod on or off (done by the loader at the next start)
		Local id:String = ModsMenuField(i, 1)
		If id = "" Or ModsMenuField(i, 0) = "loader" Then Return 0
		Local nw:String = "off"
		If ModsMenuWanted(i) = "off" Then nw = "on"
		If g_modsmenu_want = "" Then g_modsmenu_want = "|"
		g_modsmenu_want = g_modsmenu_want.Replace("|on~t" + id + "|", "|").Replace("|off~t" + id + "|", "|")
		If ModsMenuWanted(i) <> nw Then g_modsmenu_want :+ nw + "~t" + id + "|"
		Return ModsMenuOrder("")
	End Function
	Function ModsMenuOrder:Int(more:String)
		' writes mods_request.txt: every on/off that waits, then more ("check" or "restart").
		' Nothing to ask: the file goes away. 1 when it worked.
		Local s:String = ""
		For Local i:Int = 1 To g_modsmenu_n
			If ModsMenuWaits(i) Then s :+ ModsMenuWanted(i) + "~t" + ModsMenuField(i, 1) + "~r~n"
		Next
		If more <> "" Then s :+ more + "~r~n"
		Local ok:Int = 0
		If s <> ""
			Local st:TStream = WriteFile("mods_request.txt.new")
			If st = Null Then Return 0
			st.WriteString(s)
			CloseFile(st)
		EndIf
		For Local k:Int = 1 To 20
			ok = 1
			If FileType("mods_request.txt") = 1 Then ok = DeleteFile("mods_request.txt")
			If ok And s <> "" Then ok = RenameFile("mods_request.txt.new", "mods_request.txt")
			If ok Then Return 1
			Delay(10)
		Next
		Return 0
	End Function

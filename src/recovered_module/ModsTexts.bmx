' MOD LOADER FUNCTION. Not in the original binary. EVERY word of the Mods menu that a player
' can read is in this one file. Joe approves these texts: no new one and no change without him.
' For people who barely know Windows: words a seven year old reads, one thing to do at a time.
' $n is a number, $mod a mod's name, $text the "what is new" line of a mod's own update.
	Function ModsMenuText:String(k:String)
		Select k
			' the main menu's button and the screen's title
			Case "title" Return "Mods"
			' the list
			Case "list" Return "Your Mods"
			Case "col_mod" Return "Mod"
			Case "col_on" Return "On/Off"
			Case "on" Return "On"
			Case "off" Return "Off"
			Case "row_update" Return "Update"
			Case "row_updated" Return "Updated"
			Case "row_added" Return "Added"
			Case "row_broken" Return "Not working"
			Case "loader" Return "Mod loader"
			' the chosen mod
			Case "new" Return "New: $text"
			Case "turn_on" Return "Turn on"
			Case "turn_off" Return "Turn off"
			Case "will_on" Return "Click Restart game to turn it on."
			Case "will_off" Return "Click Restart game to turn it off."
			Case "get" Return "Get update"
			' the steps: one thing to do per line, every button named exactly as it is written on it
			Case "step1" Return "1. Click Get update."
			Case "step2" Return "2. Download the file."
			Case "step3" Return "3. Click Open Mods folder."
			Case "step4" Return "4. Drag the file into the folder."
			Case "step5" Return "5. Click Restart game."
			Case "hint" Return "New mod? Put it in the Mods folder, then restart the game."
			Case "folder" Return "Open Mods folder"
			' the steps for the mod loader itself (a zip with the setup in it); after step1 and step2
			Case "loader3" Return "3. Close the game."
			Case "loader4" Return "4. Open the file."
			Case "loader5" Return "5. Open NSS5-Mod-Loader-Setup."
			Case "loader6" Return "6. Click Install."
			' when something is wrong (why a mod does not work is said by the launcher, in its texts.h)
			Case "error" Return "That didn't work, please try again."
			' the bar at the bottom
			Case "check" Return "Check for updates"
			Case "checking" Return "Checking..."
			Case "restart" Return "Restart game"
			Case "status_1" Return "1 update"
			Case "status_n" Return "$n updates"
			Case "status_ok" Return "All up to date"
			Case "status_failed" Return "Could not check"
			Case "status_zip1" Return "1 new file found"
			Case "status_zipn" Return "$n new files found"
		End Select
		Return ""
	End Function

' MOD LOADER FUNCTION. Not in the original binary. The main menu's Mods button: opens the Mods
' screen (ModsMenu.bmx). Module-level (not a Type method) so the assembler emits it: a new Type
' method would be dropped, since methods come from the binary's reflection.
	Function ButtonMods:Int()
		ModsMenuOpen()
		Return 0
	End Function

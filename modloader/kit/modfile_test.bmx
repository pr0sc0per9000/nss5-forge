' Stands in for the game to test forge-lib's file lookup, without the game: test_codemods.py puts
' the whole of mods/forge-lib/code/core.bmx at CORE below and guide_data.bmx's reader at GUIDE,
' builds this, and runs it as Mods\core\nss5_forge_mods.exe in a made-up game folder.
'
'   nss5_forge_mods.exe <mod>|<file> ...    prints "<mod>|<file> -> <path ForgeModFile gives>",
'                                           then "guide <mod> <path>" for every guide.txt read
SuperStrict
Framework BRL.Blitz
Import BRL.StandardIO
Import BRL.FileSystem
Import BRL.LinkedList
Import BRL.Map
Import BRL.Stream
Import BRL.TextStream

Global g_promotionplace_int05:String = ""
Function LogLine(s:String)
End Function

'CORE

Type TForgeGuide
	Field steps:TList = New TList
	Field lock:String
End Type
Global g_forge_guidelist:TList
Global g_forge_guide_unreg:TList = New TList
Global g_forge_guide_loaded:Int
Function ForgeGuideLoadIcon(g:TForgeGuide)
End Function
Function ForgeGuideCheckAll:Int()
	Return 0
End Function
Function ForgeGuideParseFile(path:String, modname:String)
	Print "guide " + modname + " " + RealPath(path)
End Function

'GUIDE

ChangeDir(AppDir)      ' as our build does
For Local i:Int = 1 Until AppArgs.length
	Local a:String[] = AppArgs[i].Split("|")
	Local p:String = ForgeModFile(a[0], a[1])
	If p <> "" Then p = RealPath(p)
	Print AppArgs[i] + " -> " + p
Next
ForgeGuideLoadData()

/* Every text of the loader that a player can read, in one place. The comment above a text says
 * where it shows up.
 *
 * The words are for people who hardly use computers: short sentences the way people
 * talk, no file names, no log files. What went wrong in detail goes to Mods\code_mods.log and Mods\core\drop\drop.log.
 */
#ifndef TEXTS_H
#define TEXTS_H

/* ---- the small window while the game gets ready ---- */

/* title of the window and of every message */
#define T_TITLE L"New Star Soccer 5"
/* small window, at every start */
#define T_READY L"Getting the game ready..."
/* small window, the first start after installing */
#define T_FIRST L"Getting the game ready, this takes a moment..."
/* small window, a new mod is being put in; %ls is its name */
#define T_ADDING L"Adding %ls..."
/* small window, after a mod was added, changed, turned on or off */
#define T_MODS L"Getting your mods ready..."
/* small window, right before the game opens */
#define T_STARTING L"Starting the game..."
/* small window, some mods are left out, not the first time */
#define T_SOME_OFF L"Some mods don't work right now."
/* small window, the game starts without mods: Shift held, or the mods do not work, not the first time */
#define T_NO_MODS L"Starting without mods."

/* ---- messages with an OK button ---- */

/* message, a part of the mod loader is missing or cannot start */
#define T_LOADER_BROKEN "The mod loader is broken, please install it again."
/* message, first line; under it one line per mod: its name and why */
#define T_LIST_HEAD "These mods don't work right now:"
/* message, the list is too long; %d is how many more */
#define T_LIST_MORE "and %d more"
/* message, last line under the list */
#define T_LIST_END "The game starts without them."
/* message, no mod works and no single one is to blame */
#define T_ALL_BROKEN "Your mods don't work right now, so the game starts without them."
/* message, the part of the loader that builds mods is not there */
#define T_ALL_NEWER "Your mods need the newest mod loader, so the game starts without them."
/* message, the game's folder has letters or a length that the mods cannot handle */
#define T_BAD_FOLDER "Mods don't work in the folder your game is in, so the game starts without them."

/* ---- why a mod does not work: in the message above and in the Mods menu ---- */

/* why a mod does not work */
#define T_WHY_BROKEN "It doesn't work with your game."
/* why a mod does not work: the part of the loader that builds mods is not there */
#define T_WHY_NEWER "It needs the newest mod loader."
/* why a mod does not work; %s is the other mod */
#define T_WHY_MISSING "It needs the mod %s, and you don't have it."
/* why a mod does not work; %s is the other mod */
#define T_WHY_OFF "It needs the mod %s, which is turned off."
/* why a mod does not work; %s is the other mod */
#define T_WHY_OTHER "It needs the mod %s, which doesn't work."
/* why a mod does not work */
#define T_WHY_TWICE "You have it two times."
/* Mods menu, a pack with more than one mod that does not work; %d is how many more */
#define T_AND_MORE " (and %d more)"

/* ---- messages about a file the player put into Mods; %ls is its name without the ending ---- */

/* message, the file is damaged */
#define T_DROP_DAMAGED L"%ls is broken, please download it again."
/* message, the file holds a program or names that could write somewhere else */
#define T_DROP_UNSAFE L"%ls isn't safe, so it wasn't added."
/* message, the file has a password */
#define T_DROP_LOCKED L"%ls has a password, so it wasn't added."
/* message, more than 2 GB */
#define T_DROP_BIG L"%ls is too big, so it wasn't added."
/* message, there is no mod in the file */
#define T_DROP_NO_MOD L"%ls isn't a mod, so it wasn't added."
/* message, more than one mod in the file */
#define T_DROP_MANY L"%ls has more than one mod in it, so it wasn't added."
/* message, somebody put the mod loader itself into Mods */
#define T_DROP_LOADER L"The mod loader doesn't go into the Mods folder, open its file and click Install."
/* message, no space left */
#define T_DROP_FULL L"Your computer is full, so %ls wasn't added."
/* message, another program uses the mod's files */
#define T_DROP_IN_USE L"%ls couldn't be added, restart your computer and try again."
/* message, a .rar or .7z file */
#define T_DROP_ONLY_ZIP L"Only zip files work, so %ls wasn't added."
/* message, and in the Mods menu: the new version does not work */
#define T_DROP_BACK L"The new %ls doesn't work with your game, so the old one is back."
/* message, a mod that was not there before does not work */
#define T_DROP_GONE L"%ls doesn't work with your game, so it wasn't added."

/* ---- other places ---- */

/* Mods menu, name of the first row */
#define T_LOADER_NAME "Mod loader"
/* first lines of the file load_order.txt that the loader makes (winmm.c and mods_state.c) */
#define T_ORDER_HEADER \
    "# NSS5 mod load order. One folder from Mods per line.\r\n" \
    "# When two mods change the same file, the lower one wins.\r\n" \
    "# Put # in front of a line to turn that mod off.\r\n"
/* load_order.txt, one more line when there are packs */
#define T_ORDER_PACKS "# A pack's folder name stands for every mod inside it.\r\n"

#endif

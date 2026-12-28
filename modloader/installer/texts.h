/* Every word the setup shows. Nothing else in the code holds text a player can read.
   The note behind each line says where it shows up. */
#ifndef TEXTS_H
#define TEXTS_H

#define T_TITLE        L"New Star Soccer 5 Mod Loader"                  /* top bar of the window */
#define T_FILE_INFO    L"NSS5 Mod Loader Setup"                         /* name Windows shows for the program */

#define T_LOOKING      L"Looking for your game..."                      /* right after opening */
#define T_FOUND        L"Found your game"                               /* big line, game found */
#define T_INSTALL      L"Install"                                       /* left button, always there */
#define T_SAME         L"It's already installed"                        /* big line, this one is installed */
#define T_NEWER        L"You already have a newer one"                  /* big line, a newer one is installed */
#define T_PLAY         L"Play"                                          /* right button, always there. Grey until it is installed */
#define T_REMOVE       L"Remove"                                        /* small button, when it is installed. Left button after the question */

#define T_ASK          L"Remove the mod loader?"                        /* big line, after clicking Remove */
#define T_ASK_SUB      L"Your mods and saved games will stay."          /* under it */
#define T_BACK         L"Go back"                                       /* right button there */

#define T_CLOSE_GAME   L"Close the game first"                          /* big line, the game is open */
#define T_CLOSE_SUB    L"Once it's closed, this goes on by itself."     /* under it */

#define T_INSTALLING   L"Installing..."                                 /* big line, working */
#define T_REMOVING     L"Removing..."                                   /* big line, working */
#define T_DONE         L"Done"                                          /* big line, after installing */
#define T_REMOVED      L"Removed"                                       /* big line, after removing */
#define T_REMOVED_SUB  L"Your mods and saved games are still there."    /* under it */
#define T_BY_HAND      L"Steam didn't open, so start the game from there yourself." /* under the big line when Play could not open Steam */

/* The big line and the steps are the readme's exact words (README_setup.txt): players follow it
   letter by letter. Change them only together. Every step is one string of its own. */
#define T_NOT_FOUND    L"Can't find your game"                          /* big line, game not found */
#define T_NOT_SUB      L"Click Find my game, then close it once it opens." /* under it */
#define T_WRONG        L"It's not in that folder, try another one."     /* under it, after choosing a folder without the game */
#define T_NO_STEAM     L"Steam didn't open, so follow the steps below." /* under it, when the button could not open Steam */
#define T_FIND         L"Find my game"                                  /* big button, game not found. Opens the game with Steam */
#define T_CHOOSE       L"Choose folder"                                 /* small button, game not found */
#define T_PICK         L"Choose your New Star Soccer 5 folder"          /* top bar of the folder window */
#define T_STEP_1       L"1. Open Steam."                                /* small, game not found */
#define T_STEP_2       L"2. Click LIBRARY."                             /* small, game not found */
#define T_STEP_3       L"3. Find New Star Soccer 5 on the left."        /* small, game not found */
#define T_STEP_4       L"4. Right click on it."                         /* small, game not found */
#define T_STEP_5       L"5. Click Manage."                              /* small, game not found */
#define T_STEP_6       L"6. Click Browse local files (a folder will pop up)"   /* small, game not found */
#define T_STEP_7       L"7. Drag NSS5-Mod-Loader-Setup into that folder."      /* small, game not found */
#define T_STEP_8       L"8. Double click it there."                     /* small, game not found */
#define T_STEP_9       L"9. Click Install. Done!"                       /* small, game not found */

#define T_OPENING      L"Your game is opening..."                       /* big line after clicking Find my game */
#define T_OPENING_SUB  L"When it's open, just close it again."          /* under it */
#define T_FOUND_OPEN   L"Found it, now close the game"                  /* big line, the game was found because it is open */

#define T_FAILED       L"That didn't work"                              /* big line, something went wrong */
#define T_AS_BEFORE    L"Don't worry, your game is just like it was."   /* last small line there */
#define T_E_LOCKED     L"Something else is using the game, so restart your computer and try again." /* why it did not work */
#define T_E_WRITE      L"Windows won't let us change your game."        /* why it did not work */
#define T_E_SPACE      L"Your computer is full, so make some room and try again." /* why it did not work */
#define T_E_COPY       L"This only works with the game from Steam."     /* why it did not work */
#define T_E_DAMAGED    L"This file is broken, so download it again."    /* why it did not work */
#define T_HALF         L"Not finished yet"                              /* big line, putting everything back did not work either */
#define T_E_HALF       L"Restart your computer, then open this again."  /* under it */

#endif

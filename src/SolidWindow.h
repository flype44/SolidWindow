/*
 * SolidWindow - what the engine (SolidWindow.c), the tooltypes (Config.c) and the window
 * (Gui.c) share.
 */

#ifndef SOLIDWINDOW_H
#define SOLIDWINDOW_H

#include <exec/types.h>
#include <intuition/intuition.h>

/* The options a user can change. Each one is a tooltype of the program's icon. A boolean is ON
   when the tooltype is present and OFF when it is "(NAME)" or missing. */
struct Cfg
{
	BOOL Drag;		/* DRAGWINDOW  solid move by the drag bar */
	BOOL Size;		/* SIZEWINDOW  solid size by the size gadget */
	BOOL Brake;		/* SIZEBRAKE   hold a size step back while the program is behind */
	WORD Slack;		/* BRAKESLACK  messages beyond those at the press that start the brake */
	WORD Wait;		/* BRAKEWAIT   wakeups in a row the brake may hold a step back */
};

#define BROKER_NAME "SolidWindow"

#define TT_DRAG    "DRAGWINDOW"
#define TT_SIZE    "SIZEWINDOW"
#define TT_BRAKE   "SIZEBRAKE"
#define TT_SLACK   "BRAKESLACK"
#define TT_WAIT    "BRAKEWAIT"
#define TT_PRI     "CX_PRIORITY"	/* read at the start only, kept as it is by Save */

/* The Shell's command line: the same names, as keywords and switches (`SolidWindow ?` shows it). */
#define TEMPLATE   "DRAGWINDOW/S,SIZEWINDOW/S,SIZEBRAKE/S,BRAKESLACK/N/K,BRAKEWAIT/N/K,CX_PRIORITY/N/K"
#define OPT_DRAG   0
#define OPT_SIZE   1
#define OPT_BRAKE  2
#define OPT_SLACK  3
#define OPT_WAIT   4
#define OPT_PRI    5
#define OPT_COUNT  6

#define SLACK_MIN  0
#define SLACK_MAX  14		/* the engine counts at most 15 waiting messages */
#define SLACK_DEF  6
#define WAIT_MIN   1
#define WAIT_MAX   10
#define WAIT_DEF   3

/* Config.c ======================================================================= */

/* Read the options: the tooltypes of the program's icon when started from Workbench, else the
   Shell's command line (TEMPLATE). Also remembers where the icon is, for CfgSave().
   FALSE when the command line is wrong (the fault has been printed). */
BOOL CfgLoad(int argc, char **argv, struct Cfg *c, LONG *pri);

/* Write the options to the program's icon, creating it from the system's default tool icon if
   there is none. Every other tooltype and the rest of the icon are kept. */
BOOL CfgSave(const struct Cfg *c);

/* Gui.c ========================================================================== */

#define GUI_NONE    0
#define GUI_USE     1	/* take the options, close the window */
#define GUI_KEEP    2	/* take the options, keep the window (Save failed, the window says so) */
#define GUI_CANCEL  3	/* close the window, change nothing */

struct Gui
{
	struct Window *Win;
	struct Gadget *GList;
	APTR           VI;
	struct Gadget *GDrag, *GSize, *GBrake, *GSlack, *GWait, *GStatus;
	struct Cfg     Work;			/* what the gadgets show: only "Use" and "Save" hand it over */
	WORD           FrameX, FrameY, FrameW, FrameH;	/* window coordinates */
	BOOL           HavePos;			/* the window has been open: reopen it where it was */
	WORD           LastX, LastY;
};

BOOL  GuiOpen(struct Gui *g, const struct Cfg *cur);
void  GuiClose(struct Gui *g);
ULONG GuiSignal(const struct Gui *g);			/* 0 when the window is closed */
int   GuiHandle(struct Gui *g, struct Cfg *out);	/* one GUI_* result; *out set unless NONE/CANCEL */

#endif

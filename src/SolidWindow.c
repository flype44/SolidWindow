/*
 * SolidWindow - solid (opaque) window move and size, as a commodity without a GUI.
 *
 * Tooltypes (a boolean is ON when the tooltype is present; rename "(DRAGWINDOW)" to
 * "DRAGWINDOW" to switch it on):
 *
 *   DRAGWINDOW      move a window by its drag bar, the window follows the pointer
 *   SIZEWINDOW      size a window by its size gadget, the window follows the pointer
 *   CX_PRIORITY=n   commodity priority (default 0)
 *
 * From a Shell the same words are the arguments: SolidWindow DRAGWINDOW SIZEWINDOW
 *
 * How it works
 *   An input handler (priority 51, ahead of Intuition) watches the left button. A press on
 *   a window's system drag bar or size gadget, with the matching option on, is swallowed
 *   so that Intuition never starts its own outline drag. The main task then asks Intuition
 *   for MoveWindow()/SizeWindow() steps. Both are asynchronous, so at most ONE request is
 *   in flight: the next one is sent once the window has taken the last one (or after
 *   MAXSTALL wakeups, when Intuition clamped it). Every step aims at the position given by
 *   the pointer since the press, so nothing accumulates when a step is skipped or clamped.
 *
 * The handler only decides and signals; every Intuition call that may wait is made by the
 * main task.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/interrupts.h>
#include <exec/execbase.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <dos/dos.h>
#include <graphics/layers.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <libraries/commodities.h>
#include <graphics/gfxbase.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/layers.h>
#include <proto/commodities.h>

#include "SolidWindow.h"

#ifndef BUILD_DATE
#define BUILD_DATE "22.11.2026"
#endif

const char VersionTag[] = "$VER: SolidWindow 1.1 (" BUILD_DATE ")";

#define HANDLER_PRI  51		/* above Intuition (50); commodities.library's own handler is 51 too */
#define MAXSTALL     8		/* wakeups to wait for a request before assuming it was clamped */

/* Size brake. A program that redraws on every IDCMP_NEWSIZE falls behind when it is sent 50 a
   second: its port fills up and the drag lags long after the pointer stopped. While the port holds
   more than Cfg.Slack messages beyond what it held at the press, the next size step is held
   back, for at most Cfg.Wait wakeups in a row (a wakeup comes with every pointer position, about
   20 ms apart): the brake can slow a drag down, never freeze it. The count stops at PEND_CAP.
   Slack and Wait are tooltypes, set from the window. */
#define PEND_CAP        15
#define PEND_SCAN       64		/* messages looked at, at most, under Forbid() */

#define ASM(reg) __asm(reg)

/* Telemetry (build with -DSW_STATS) ================================================ */
/* A public semaphore named "SolidWindow.telemetry" is followed by plain counters, read from outside.
   Every time is in EClock ticks (the frequency is in the block). The handler writes only the Hdl*
   fields, the main task all the others: no field has two writers. Without -DSW_STATS every
   ST_* macro is empty and none of this is compiled. */

#ifdef SW_STATS
#include <string.h>
#include <exec/semaphores.h>
#include <devices/timer.h>
#include <proto/timer.h>
#include <devices/brcmtimer.h>		/* brcm-timer.device SDK: see BRCM_SDK in the Makefile */
#include <proto/brcmtimer.h>

#define STATS_NAME   "SolidWindow.telemetry"
#define STATS_MAGIC  0x5357544CUL	/* 'SWTL' */
#define STATS_LAYOUT 5
#define HIST         24		/* bucket n: values whose highest set bit is n */
#define PEND_CLS     8		/* kinds of waiting message */

/* 0 NEWSIZE, 1 REFRESHWINDOW, 2 INTUITICKS, 3 MOUSEMOVE, 4 MOUSEBUTTONS, 5 IDCMPUPDATE,
   6 ACTIVEWINDOW/INACTIVEWINDOW, 7 anything else */
static UWORD ClsIndex(ULONG c)
{
	switch (c)
	{
		case IDCMP_NEWSIZE:        return 0;
		case IDCMP_REFRESHWINDOW:  return 1;
		case IDCMP_INTUITICKS:     return 2;
		case IDCMP_MOUSEMOVE:      return 3;
		case IDCMP_MOUSEBUTTONS:   return 4;
		case IDCMP_IDCMPUPDATE:    return 5;
		case IDCMP_ACTIVEWINDOW:
		case IDCMP_INACTIVEWINDOW: return 6;
	}
	return 7;
}

struct Hist
{
	ULONG N, Sum, Max;
	ULONG Bucket[HIST];
};

struct SWStats
{
	struct SignalSemaphore Sem;	/* sizeof differs per NDK: the reader finds Magic after it */
	ULONG Magic;
	ULONG Layout;
	ULONG Freq;			/* EClock ticks per second */

	ULONG HdlPress;			/* left button presses seen while idle */
	ULONG HdlStart;			/* ... that started a session */
	ULONG HdlMoves;			/* pointer moves seen during a session */
	ULONG HdlTimer;			/* timer events seen during a session */
	ULONG HdlClass[16];		/* every event class seen during a session, by ie_Class */

	ULONG Sessions, SessionsSize;
	ULONG Wakeups;			/* Work() calls in PH_ACTIVE */
	ULONG SnapFail;
	ULONG NotSettled;		/* Step() found the last request still pending */
	ULONG SetMatch, SetChanged, SetStall;
	ULONG SameTarget;		/* nothing to do: window already at the target */
	ULONG Steps;			/* MoveWindow/SizeWindow calls */
	ULONG EndNoInit;		/* PH_ENDING reached without PH_ACTIVE having run: stale state */
	ULONG EndStall;			/* PH_ENDING: first Settled() succeeded by MAXSTALL, last step lost */
	ULONG EndTries;			/* Delay(1) waits in PH_ENDING */
	ULONG Braked;			/* size steps held back by the brake */
	ULONG BrakeForced;		/* ... let through after BRAKE_MAXWAKE wakeups in a row */

	ULONG LagSum, LagMax;		/* pixels the window was behind the pointer when a step was issued */
	ULONG StepsSessMax;
	struct Hist Latency;		/* step issued -> window seen at that value (or changed) */
	struct Hist Gap;		/* between two issued steps of one session */
	struct Hist Session;		/* press -> end */
	ULONG Pend[PEND_CAP + 1];	/* steps issued while n messages waited at the IDCMP port: the program's lag */
	ULONG PendCls[PEND_CLS];	/* the waiting messages seen at those steps, by kind */

	/* main task private */
	ULONG ReqT, LastT, StartT, SessSteps;
};

static struct SWStats Stats;
static struct timerequest *TimerReq;
struct Device *TimerBase;
struct Device *BrcmTimerBase;	/* DEVS:brcm-timer.device (Emu68/Pi): preferred, 0.15 us a reading against 20 */

/* The EClock of the device in use; Freq says which one (1000000 = brcm-timer.device). */
static ULONG Now(void)
{
	struct EClockVal ev;

	if (BrcmTimerBase) BTIM_ReadEClock(&ev);
	else               ReadEClock(&ev);
	return ev.ev_lo;
}

static void HistAdd(struct Hist *h, ULONG v)
{
	ULONG b = 0;

	h->N++;
	h->Sum += v;
	if (v > h->Max) h->Max = v;
	while (v > 1 && b < HIST - 1) { v >>= 1; b++; }
	h->Bucket[b]++;
}

static BOOL StatsOpen(struct MsgPort *port)
{
	struct EClockVal ev;

	if (!(TimerReq = (struct timerequest *)CreateIORequest(port, sizeof(struct timerequest))))
		return FALSE;
	if (!OpenDevice(BRCMTIMERNAME, UNIT_MICROHZ, (struct IORequest *)TimerReq, 0))
	{
		BrcmTimerBase = TimerReq->tr_node.io_Device;
		Stats.Freq = BTIM_ReadEClock(&ev);
	}
	else if (!OpenDevice("timer.device", UNIT_MICROHZ, (struct IORequest *)TimerReq, 0))
	{
		TimerBase = TimerReq->tr_node.io_Device;
		Stats.Freq = ReadEClock(&ev);
	}
	else
	{
		return FALSE;
	}
	Stats.Magic = STATS_MAGIC;
	Stats.Layout = STATS_LAYOUT;
	InitSemaphore(&Stats.Sem);
	Stats.Sem.ss_Link.ln_Name = STATS_NAME;
	AddSemaphore(&Stats.Sem);
	return TRUE;
}

static void StatsClose(void)
{
	if (Stats.Magic)
	{
		RemSemaphore(&Stats.Sem);
		Stats.Magic = 0;
	}
	if (TimerReq)
	{
		if (TimerBase || BrcmTimerBase) CloseDevice((struct IORequest *)TimerReq);
		DeleteIORequest((struct IORequest *)TimerReq);
		TimerReq = NULL;
		TimerBase = NULL;
		BrcmTimerBase = NULL;
	}
}

#define ST_INC(f)          (Stats.f++)
#define ST_CLASS(c)        do { if ((c) < 16) Stats.HdlClass[c]++; } while (0)
#define ST_SESSION_BEGIN(k) do { Stats.Sessions++; Stats.StartT = Now(); Stats.SessSteps = 0; Stats.LastT = 0; \
                                 if ((k) == KIND_SIZE) Stats.SessionsSize++; } while (0)
#define ST_SESSION_END()   do { HistAdd(&Stats.Session, Now() - Stats.StartT); \
                                 if (Stats.SessSteps > Stats.StepsSessMax) Stats.StepsSessMax = Stats.SessSteps; } while (0)
#define ST_STEP(lag, s)    do { ULONG t = Now(); UWORD k; Stats.Steps++; Stats.SessSteps++; Stats.Pend[(s)->Pend]++; \
                                 for (k = 0; k < PEND_CLS; k++) Stats.PendCls[k] += (s)->PendCls[k]; \
                                 Stats.LagSum += (lag); if ((lag) > Stats.LagMax) Stats.LagMax = (lag); \
                                 if (Stats.LastT) HistAdd(&Stats.Gap, t - Stats.LastT); \
                                 Stats.LastT = Stats.ReqT = t; } while (0)
#define ST_LATENCY()       HistAdd(&Stats.Latency, Now() - Stats.ReqT)
#else
#define ST_INC(f)           ((void)0)
#define ST_CLASS(c)         ((void)0)
#define ST_SESSION_BEGIN(k) ((void)0)
#define ST_SESSION_END()    ((void)0)
#define ST_STEP(lag, s)     ((void)0)
#define ST_LATENCY()        ((void)0)
#endif

/* Session phases, owned by the handler except where noted. */
#define PH_IDLE    0
#define PH_ACTIVE  1		/* button held, main task follows the pointer */
#define PH_ENDING  2		/* button released: main task applies the last step, then sets PH_IDLE */

#define KIND_DRAG  0
#define KIND_SIZE  1

struct SW
{
	/* set once before the handler is installed */
	struct Task *MainTask;
	ULONG        WorkMask;
	volatile BOOL DoDrag;		/* the options: the window can change them while we run */
	volatile BOOL DoSize;
	volatile BOOL Brake;
	volatile WORD Slack;
	volatile WORD Wait;
	volatile BOOL Enabled;		/* Exchange can disable us */

	/* the session: written by the handler while PH_IDLE, read by the main task afterwards */
	volatile UBYTE Phase;
	UBYTE          Kind;
	struct Window *Win;
	struct Screen *Scr;
	WORD           StartMX, StartMY;	/* pointer at the press, screen coordinates */
	WORD           StartA, StartB;		/* left/top for a move, width/height for a size */

	/* main task only */
	WORD           ReqA, ReqB;		/* last requested value */
	WORD           PrevA, PrevB;		/* window value when it was requested */
	WORD           Stall;
	BOOL           Activated;
	UWORD          PendBase;		/* messages at the port at the press: the brake's zero */
	WORD           Braked;			/* wakeups in a row that the brake held the step back */
};

struct Snap
{
	WORD CurA, CurB;		/* window left/top or width/height right now */
	WORD MX, MY;			/* pointer, screen coordinates */
	WORD MinA, MinB;
	WORD MaxA, MaxB;
	UWORD Pend;			/* messages waiting at the window's IDCMP port (size only), see PEND_CAP */
#ifdef SW_STATS
	UBYTE PendCls[PEND_CLS];	/* ... of which this many per kind, see ClsIndex() */
#endif
};

struct IntuitionBase *IntuitionBase;
struct Library       *LayersBase;
struct Library       *CxBase;
struct Library       *IconBase;
struct Library       *GadToolsBase;
struct GfxBase       *GfxBase;

static struct SW SW;

/* HitTest ====================================================================== */
/* Called with IBase locked and the screen's layer lock held, so the window cannot go away.
   Looks at the gadget under the pointer, exactly the first one in the window's list that
   contains it, like Intuition does: a depth or zoom gadget in front of the drag bar wins. */

static BOOL HitTest(struct SW *sw, struct Window *win, struct Screen *scr)
{
	struct Gadget *g;
	LONG mx = scr->MouseX - win->LeftEdge;
	LONG my = scr->MouseY - win->TopEdge;

	for (g = win->FirstGadget; g; g = g->NextGadget)
	{
		LONG x1 = g->LeftEdge, y1 = g->TopEdge, x2, y2;

		if (g->Flags & GFLG_RELRIGHT)  x1 += win->Width - 1;
		if (g->Flags & GFLG_RELBOTTOM) y1 += win->Height - 1;
		x2 = x1 + g->Width - 1;
		y2 = y1 + g->Height - 1;
		if (g->Flags & GFLG_RELWIDTH)  x2 += win->Width;
		if (g->Flags & GFLG_RELHEIGHT) y2 += win->Height;

		if (mx < x1 || mx > x2 || my < y1 || my > y2) continue;

		if (!(g->GadgetType & GTYP_SYSGADGET)) return FALSE;	/* the program's own gadget */
		switch (g->GadgetType & GTYP_SYSTYPEMASK)
		{
			case GTYP_WDRAGGING:
				if (!sw->DoDrag) return FALSE;
				sw->Kind = KIND_DRAG;
				sw->StartA = win->LeftEdge;
				sw->StartB = win->TopEdge;
				return TRUE;
			case GTYP_SIZING:
				if (!sw->DoSize) return FALSE;
				sw->Kind = KIND_SIZE;
				sw->StartA = win->Width;
				sw->StartB = win->Height;
				return TRUE;
		}
		return FALSE;		/* some other system gadget is on top */
	}
	return FALSE;
}

/* TryStart ===================================================================== */
/* Handler context. TRUE: a session has started and the press must be swallowed. The layer
   lock is only ATTEMPTED: input.device must never wait for it, an application may hold it. */

static BOOL TryStart(struct SW *sw)
{
	struct Screen *scr;
	struct Layer *lay;
	struct Window *win;
	BOOL hit = FALSE;
	ULONG lock;

	lock = LockIBase(0);
	for (scr = IntuitionBase->FirstScreen;
	     scr && scr->TopEdge > 0 && scr->MouseY < 0;
	     scr = scr->NextScreen);

	if (scr && AttemptSemaphore(&scr->LayerInfo.Lock))
	{
		lay = WhichLayer(&scr->LayerInfo, scr->MouseX, scr->MouseY);
		win = lay ? (struct Window *)lay->Window : NULL;
		if (win && win->WScreen == scr && !(lay->Flags & LAYERBACKDROP) && !win->FirstRequest)
		{
			if (HitTest(sw, win, scr))
			{
				sw->Win = win;
				sw->Scr = scr;
				sw->StartMX = scr->MouseX;
				sw->StartMY = scr->MouseY;
				hit = TRUE;
			}
		}
		ReleaseSemaphore(&scr->LayerInfo.Lock);
	}
	UnlockIBase(lock);
	return hit;
}

/* HandleEvent ================================================================== */
/* TRUE: pass the event on, FALSE: swallow it. */

static BOOL HandleEvent(struct SW *sw, struct InputEvent *ie)
{
	UWORD code;

	if (sw->Phase == PH_ACTIVE) ST_CLASS(ie->ie_Class);
	switch (ie->ie_Class)
	{
		case IECLASS_POINTERPOS:		/* a pointer that reports positions, not deltas */
		case IECLASS_NEWPOINTERPOS:		/* ... and the tablets' kind of it, as ClickToFront treats both */
			if (sw->Phase == PH_ACTIVE) Signal(sw->MainTask, sw->WorkMask);
			return TRUE;

		case IECLASS_TIMER:
			/* the pointer may have stopped while a request was outstanding: wake the main task */
			if (sw->Phase == PH_ACTIVE)
			{
				ST_INC(HdlTimer);
				Signal(sw->MainTask, sw->WorkMask);
			}
			return TRUE;

		case IECLASS_RAWMOUSE:
			code = ie->ie_Code;
			switch (sw->Phase)
			{
				case PH_IDLE:
					if (code == IECODE_LBUTTON) ST_INC(HdlPress);
					if (sw->Enabled && code == IECODE_LBUTTON &&
					    !(ie->ie_Qualifier & (IEQUALIFIER_RBUTTON | IEQUALIFIER_MIDBUTTON)) &&
					    TryStart(sw))
					{
						ST_INC(HdlStart);
						sw->Phase = PH_ACTIVE;
						Signal(sw->MainTask, sw->WorkMask);
						return FALSE;
					}
					return TRUE;

				case PH_ACTIVE:
					if (code == IECODE_NOBUTTON)		/* pointer moved: Intuition still gets it */
					{
						ST_INC(HdlMoves);
						Signal(sw->MainTask, sw->WorkMask);
						return TRUE;
					}
					/* the left button up, or any other button: the session ends */
					sw->Phase = PH_ENDING;
					Signal(sw->MainTask, sw->WorkMask);
					return FALSE;
			}
			return TRUE;
	}
	return TRUE;
}

/* input.device hands over a CHAIN of events. Each is looked at; a swallowed one is
   unlinked and the rest of the chain goes on (RKRM Devices: a handler may return 0 only
   when the event has no links). */

static struct InputEvent *HandlerCode(register struct InputEvent *ie ASM("a0"),
                                      register struct SW *sw ASM("a1"))
{
	struct InputEvent *head = ie, *prev = NULL, *next;

	for (; ie; ie = next)
	{
		next = ie->ie_NextEvent;
		if (HandleEvent(sw, ie))
		{
			prev = ie;
		}
		else
		{
			if (prev) prev->ie_NextEvent = next; else head = next;
		}
	}
	return head;
}

/* Snapshot ===================================================================== */
/* Is the session's window still open? If so, read what a step needs, all under IBase. */

static BOOL Snapshot(const struct SW *sw, struct Snap *s)
{
	struct Screen *scr;
	struct Window *w;
	BOOL ok = FALSE;
	ULONG lock = LockIBase(0);

	for (scr = IntuitionBase->FirstScreen; scr && !ok; scr = scr->NextScreen)
	{
		if (scr != sw->Scr) continue;
		for (w = scr->FirstWindow; w; w = w->NextWindow)
		{
			if (w != sw->Win) continue;
			s->MX = scr->MouseX;
			s->MY = scr->MouseY;
#ifdef SW_STATS
			memset(s->PendCls, 0, sizeof(s->PendCls));
#endif
			s->Pend = 0;
#ifndef SW_STATS		/* the measuring build counts for a move too, to compare the programs */
			if (sw->Kind == KIND_SIZE && sw->Brake)
#endif
			if (w->UserPort)
			{
				struct Node *n;
				UWORD seen = 0;

				/* Every message counts, not only NEWSIZE and REFRESHWINDOW: the program takes its
				   messages in order, so a MOUSEMOVE ahead of a refresh delays it just as much.
				   (Counting only the two kinds was tried on AmiTracker 2026-11-21: the brake
				   let go too early and the lag came back.) */
				Forbid();		/* nobody may reply to or take a message while we count */
				for (n = w->UserPort->mp_MsgList.lh_Head;
				     n->ln_Succ && s->Pend < PEND_CAP && seen < PEND_SCAN; n = n->ln_Succ, seen++)
				{
					s->Pend++;
#ifdef SW_STATS
					s->PendCls[ClsIndex(((struct IntuiMessage *)n)->Class)]++;
#endif
				}
				Permit();
			}
			if (sw->Kind == KIND_DRAG)
			{
				s->CurA = w->LeftEdge;  s->CurB = w->TopEdge;
			}
			else
			{
				s->CurA = w->Width;     s->CurB = w->Height;
				s->MinA = w->MinWidth;  s->MinB = w->MinHeight;
				s->MaxA = w->MaxWidth;  s->MaxB = w->MaxHeight;
			}
			ok = TRUE;
			break;
		}
	}
	UnlockIBase(lock);
	return ok;
}

/* Settled ====================================================================== */
/* MoveWindow()/SizeWindow() are asynchronous. Has Intuition taken the last request? Yes if
   the window has the requested value, or has changed at all since we asked (a program may
   adjust a size), or if we have waited MAXSTALL times (the request was clamped). */

#define NOT_YET  0
#define BY_MATCH 1		/* the window has the requested value */
#define BY_MOVE  2		/* it changed since the request */
#define BY_STALL 3		/* MAXSTALL wakeups went by */

static int Settled(struct SW *sw, const struct Snap *s)
{
	int why = NOT_YET;

	if (s->CurA == sw->ReqA && s->CurB == sw->ReqB) why = BY_MATCH;
	else if (s->CurA != sw->PrevA || s->CurB != sw->PrevB) why = BY_MOVE;
	else if (++sw->Stall >= MAXSTALL) why = BY_STALL;

	if (why) sw->Stall = 0;
	return why;
}

/* Step ========================================================================= */
/* Aim at where the pointer says the window should be, if the last request is done. */

static void Step(struct SW *sw, const struct Snap *s, BOOL brake)
{
	LONG ta, tb;
	int why = Settled(sw, s);

	if (!why)
	{
		ST_INC(NotSettled);
		return;
	}
#ifdef SW_STATS
	if (why == BY_MATCH) ST_INC(SetMatch); else if (why == BY_MOVE) ST_INC(SetChanged); else ST_INC(SetStall);
	if (Stats.ReqT && why != BY_STALL) ST_LATENCY();
	Stats.ReqT = 0;
#endif

	ta = sw->StartA + (s->MX - sw->StartMX);
	tb = sw->StartB + (s->MY - sw->StartMY);
	if (sw->Kind == KIND_SIZE)
	{
		if (ta < s->MinA) ta = s->MinA;
		if (tb < s->MinB) tb = s->MinB;
		if (s->MaxA > 0 && ta > s->MaxA) ta = s->MaxA;
		if (s->MaxB > 0 && tb > s->MaxB) tb = s->MaxB;
	}
	if (ta == s->CurA && tb == s->CurB)
	{
		ST_INC(SameTarget);
		return;
	}

	/* The program is behind on its messages: let it catch up, but never for long. The last step
	   of a drag (brake FALSE) is always issued. */
	if (brake && sw->Kind == KIND_SIZE && sw->Brake && s->Pend > sw->PendBase + sw->Slack)
	{
		if (sw->Braked < sw->Wait)
		{
			sw->Braked++;
			ST_INC(Braked);
			return;
		}
		ST_INC(BrakeForced);
	}
	sw->Braked = 0;

#ifdef SW_STATS
	{
		LONG da = ta > s->CurA ? ta - s->CurA : s->CurA - ta;
		LONG db = tb > s->CurB ? tb - s->CurB : s->CurB - tb;

		ST_STEP((ULONG)(da > db ? da : db), s);
	}
#endif
	sw->ReqA = ta;  sw->ReqB = tb;
	sw->PrevA = s->CurA;  sw->PrevB = s->CurB;
	if (sw->Kind == KIND_DRAG) MoveWindow(sw->Win, ta - s->CurA, tb - s->CurB);
	else                       SizeWindow(sw->Win, ta - s->CurA, tb - s->CurB);
}

/* Work ========================================================================= */

static void Work(struct SW *sw)
{
	struct Snap s;

	switch (sw->Phase)
	{
		case PH_ACTIVE:
			ST_INC(Wakeups);
			if (!Snapshot(sw, &s))
			{
				ST_INC(SnapFail);
				sw->Phase = PH_IDLE;		/* the window closed under the drag */
				return;
			}
			if (!sw->Activated)
			{
				/* Intuition never saw the press, so it did not activate the window */
				ST_SESSION_BEGIN(sw->Kind);
				sw->Activated = TRUE;
				sw->ReqA = sw->PrevA = s.CurA;
				sw->ReqB = sw->PrevB = s.CurB;
				sw->Stall = 0;
				sw->PendBase = s.Pend;
				sw->Braked = 0;
				ActivateWindow(sw->Win);
			}
			Step(sw, &s, TRUE);
			break;

		case PH_ENDING:
		{
			WORD tries;

			if (!sw->Activated) ST_INC(EndNoInit);
			/* Last step: wait (bounded) for the previous request, then aim at the final
			   pointer position. The pointer is read now, after Intuition has processed the
			   button-up event, so it is the true release point. */
			for (tries = 0; tries < 25; tries++)
			{
				int why;

				if (!Snapshot(sw, &s)) break;
				why = Settled(sw, &s);
				if (why)
				{
					if (why == BY_STALL) ST_INC(EndStall);
					Step(sw, &s, FALSE);
					break;
				}
				ST_INC(EndTries);
				Delay(1);
			}
			if (sw->Activated) ST_SESSION_END();
			if (Snapshot(sw, &s)) ActivateWindow(sw->Win);
			sw->Activated = FALSE;
			sw->Phase = PH_IDLE;
			break;
		}
	}
}

/* Options ====================================================================== */
/* The tooltypes are read and written by Config.c; the options window works on a copy. A session
   in progress keeps going: DoDrag and DoSize only matter when the next one starts. */

static void Apply(struct SW *sw, const struct Cfg *c)
{
	sw->DoDrag = c->Drag;
	sw->DoSize = c->Size;
	sw->Brake = c->Brake;
	sw->Slack = c->Slack;
	sw->Wait = c->Wait;
}

static void Current(const struct SW *sw, struct Cfg *c)
{
	c->Drag = sw->DoDrag;
	c->Size = sw->DoSize;
	c->Brake = sw->Brake;
	c->Slack = sw->Slack;
	c->Wait = sw->Wait;
}

/* Exchange's "Show Interface", or the program started a second time. */

static void ShowGui(struct Gui *gui)
{
	struct Cfg c;

	if (gui->Win)
	{
		WindowToFront(gui->Win);
		ActivateWindow(gui->Win);
		return;
	}
	Current(&SW, &c);
	if (!GuiOpen(gui, &c)) DisplayBeep(NULL);
}

/* main ========================================================================= */

int main(int argc, char **argv)
{
	struct MsgPort *cxport = NULL, *ioport = NULL;
	struct IOStdReq *ioreq = NULL;
	struct Interrupt handler;
	struct NewBroker nb;
	CxObj *broker = NULL;
	struct Gui gui = { NULL };
	struct Cfg cfg;
	BYTE worksig = -1;
	BOOL devopen = FALSE, installed = FALSE, quit = FALSE;
	LONG pri, err = 0;
	int rc = RETURN_FAIL;

	if (!(IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39)) ||
	    !(LayersBase = OpenLibrary("layers.library", 39)) ||
	    !(CxBase = OpenLibrary("commodities.library", 39)) ||
	    !(IconBase = OpenLibrary("icon.library", 39)))
	{
		goto done;
	}
	/* the window is optional: without these libraries the program still works from its tooltypes */
	GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
	GadToolsBase = OpenLibrary("gadtools.library", 39);

	if (!CfgLoad(argc, argv, &cfg, &pri)) goto done;
	Apply(&SW, &cfg);		/* both switches off is allowed: the window can turn them on */

	SW.MainTask = FindTask(NULL);
	if ((worksig = AllocSignal(-1)) == -1) goto done;
	SW.WorkMask = 1UL << worksig;
	SW.Enabled = TRUE;

	if (!(cxport = CreateMsgPort())) goto done;
	nb.nb_Version = NB_VERSION;
	nb.nb_Name = BROKER_NAME;
	nb.nb_Title = "SolidWindow 1.1";
	nb.nb_Descr = "Solid window move and size";
	nb.nb_Unique = NBU_UNIQUE | NBU_NOTIFY;
	nb.nb_Flags = COF_SHOW_HIDE;	/* Exchange's Show/Hide Interface buttons */
	nb.nb_Pri = pri;
	nb.nb_Port = cxport;
	nb.nb_ReservedChannel = 0;
	if (!(broker = CxBroker(&nb, &err)))
	{
		if (err == CBERR_DUP) rc = RETURN_OK;	/* already running, it has been told */
		goto done;
	}

	if (!(ioport = CreateMsgPort()) ||
	    !(ioreq = (struct IOStdReq *)CreateIORequest(ioport, sizeof(struct IOStdReq))) ||
	    OpenDevice("input.device", 0, (struct IORequest *)ioreq, 0))
	{
		goto done;
	}
	devopen = TRUE;
#ifdef SW_STATS
	StatsOpen(ioport);			/* telemetry is optional: a failure only leaves it off */
#endif

	handler.is_Node.ln_Type = NT_INTERRUPT;
	handler.is_Node.ln_Pri = HANDLER_PRI;
	handler.is_Node.ln_Name = BROKER_NAME;
	handler.is_Data = &SW;
	handler.is_Code = (void (*)())HandlerCode;
	ioreq->io_Command = IND_ADDHANDLER;
	ioreq->io_Data = &handler;
	DoIO((struct IORequest *)ioreq);
	installed = TRUE;

	ActivateCxObj(broker, TRUE);
	rc = RETURN_OK;

	while (!quit)
	{
		ULONG guisig = GuiSignal(&gui);
		ULONG sigs = Wait(SW.WorkMask | (1UL << cxport->mp_SigBit) | guisig |
		                  SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_E | SIGBREAKF_CTRL_F);
		CxMsg *msg;

		/* the signals of the system's commodities: Ctrl-C and Ctrl-E quit, Ctrl-F shows the window */
		if (sigs & (SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_E)) quit = TRUE;
		if (sigs & SIGBREAKF_CTRL_F) ShowGui(&gui);
		if (sigs & SW.WorkMask) Work(&SW);
		if (guisig && (sigs & guisig))
		{
			int res = GuiHandle(&gui, &cfg);

			if (res == GUI_USE || res == GUI_KEEP) Apply(&SW, &cfg);
			if (res == GUI_USE || res == GUI_CANCEL) GuiClose(&gui);
		}

		while ((msg = (CxMsg *)GetMsg(cxport)))
		{
			ULONG type = CxMsgType(msg);
			ULONG id = CxMsgID(msg);

			ReplyMsg((struct Message *)msg);
			if (type == CXM_COMMAND)
			{
				switch (id)
				{
					case CXCMD_DISABLE: SW.Enabled = FALSE; ActivateCxObj(broker, FALSE); break;
					case CXCMD_ENABLE:  SW.Enabled = TRUE;  ActivateCxObj(broker, TRUE);  break;
					case CXCMD_APPEAR:
					case CXCMD_UNIQUE:  ShowGui(&gui); break;	/* UNIQUE: started again */
					case CXCMD_DISAPPEAR: GuiClose(&gui); break;
					case CXCMD_KILL:    quit = TRUE; break;
				}
			}
		}
	}

done:
	if (installed)
	{
		SW.Enabled = FALSE;
		ioreq->io_Command = IND_REMHANDLER;
		ioreq->io_Data = &handler;
		DoIO((struct IORequest *)ioreq);
		if (SW.Phase != PH_IDLE)
		{
			SW.Phase = PH_ENDING;	/* the handler is gone: finish a drag it left running */
			Work(&SW);
		}
	}
#ifdef SW_STATS
	StatsClose();
#endif
	if (devopen) CloseDevice((struct IORequest *)ioreq);
	if (ioreq) DeleteIORequest((struct IORequest *)ioreq);
	if (ioport) DeleteMsgPort(ioport);
	if (broker)
	{
		struct Message *m;

		DeleteCxObjAll(broker);
		while ((m = GetMsg(cxport))) ReplyMsg(m);
	}
	if (cxport) DeleteMsgPort(cxport);
	if (worksig != -1) FreeSignal(worksig);
	GuiClose(&gui);
	if (GadToolsBase) CloseLibrary(GadToolsBase);
	if (GfxBase) CloseLibrary((struct Library *)GfxBase);
	if (IconBase) CloseLibrary(IconBase);
	if (CxBase) CloseLibrary(CxBase);
	if (LayersBase) CloseLibrary(LayersBase);
	if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
	return rc;
}

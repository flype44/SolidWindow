/*
 * SolidWindow - the options window (GadTools), opened by Exchange's "Show Interface".
 *
 * The window edits a copy of the options. "Use" hands the copy to the program and closes,
 * "Save" does the same and also writes the tooltypes of the icon, "Cancel" (or the close
 * gadget, or Esc) drops the copy. The layout follows the screen's font.
 */

#include <exec/types.h>
#include <graphics/gfxbase.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>

#include "SolidWindow.h"

#define ID_DRAG    1
#define ID_SIZE    2
#define ID_BRAKE   3
#define ID_SLACK   4
#define ID_WAIT    5
#define ID_STATUS  6
#define ID_SAVE    7
#define ID_USE     8
#define ID_CANCEL  9

/* Layout, in pixels */
#define MARGIN     8		/* around the frame */
#define PAD        12		/* inside the frame, left and right */
#define VGAP       6
#define CHECKW     26		/* GadTools' check box */

extern struct Library *GadToolsBase;
extern struct GfxBase *GfxBase;

/* Width of a label as it is drawn: the '_' that marks a shortcut is not. */

static WORD LabelW(struct RastPort *rp, const char *s)
{
	char buf[40];
	WORD n = 0;

	for (; *s && n < (WORD)sizeof(buf) - 1; s++)
		if (*s != '_') buf[n++] = *s;
	return TextLength(rp, buf, n);
}

static WORD Max(WORD a, WORD b)
{
	return a > b ? a : b;
}

static void Place(struct NewGadget *ng, WORD x, WORD y, WORD w, WORD h,
                  const char *text, UWORD id, ULONG flags)
{
	ng->ng_LeftEdge = x;
	ng->ng_TopEdge = y;
	ng->ng_Width = w;
	ng->ng_Height = h;
	ng->ng_GadgetText = (UBYTE *)text;
	ng->ng_GadgetID = id;
	ng->ng_Flags = flags;
}

/* GuiOpen ======================================================================= */

BOOL GuiOpen(struct Gui *g, const struct Cfg *cur)
{
	struct Screen *scr;
	struct RastPort *rp;
	struct Gadget *gad;
	struct NewGadget ng;
	WORD fh, rowh, offx, offy, wCheck, wSlider, xSlider, sliderW, rightA, rightB;
	WORD frameW, frameH, r1, r2, r3, r4, r5, statusY, buttonsY, bw, innerW, innerH, winW, winH;

	if (g->Win) return TRUE;
	if (!GadToolsBase || !GfxBase) return FALSE;
	if (!(scr = LockPubScreen(NULL))) return FALSE;

	g->Work = *cur;
	rp = &scr->RastPort;
	fh = rp->TxHeight;
	rowh = fh + 6;
	offx = scr->WBorLeft;
	offy = scr->WBorTop + fh + 1;

	if (!(g->VI = GetVisualInfo(scr, TAG_DONE))) goto fail;

	/* Widths first: the check box labels are on the right of their box, the slider labels on
	   the left of their slider, and the level of a slider is on its right. */
	wCheck = Max(Max(LabelW(rp, "Solid _move"), LabelW(rp, "Solid s_ize")), LabelW(rp, "Size _brake"));
	wSlider = Max(LabelW(rp, "Threshold"), LabelW(rp, "Max wait"));
	xSlider = MARGIN + PAD + wSlider + 8;
	sliderW = TextLength(rp, "0000000000000000", 16);
	rightA = MARGIN + PAD + CHECKW + 6 + wCheck;
	rightB = xSlider + sliderW + 8 + TextLength(rp, "00", 2);
	frameW = Max(rightA, rightB) + PAD - MARGIN;

	r1 = MARGIN + 8;
	r2 = r1 + rowh + VGAP;
	r3 = r2 + rowh + VGAP + 6;
	r4 = r3 + rowh + VGAP;
	r5 = r4 + rowh + VGAP;
	frameH = r5 + rowh + 8 - MARGIN;
	statusY = MARGIN + frameH + VGAP;
	buttonsY = statusY + rowh + VGAP;
	bw = Max(Max(LabelW(rp, "Save"), LabelW(rp, "Use")), LabelW(rp, "Cancel")) + 24;
	innerW = frameW + 2 * MARGIN;
	innerH = buttonsY + rowh + MARGIN;

	ng.ng_TextAttr = scr->Font;
	ng.ng_VisualInfo = g->VI;

	gad = CreateContext(&g->GList);

	Place(&ng, offx + MARGIN + PAD, offy + r1, CHECKW, rowh, "Solid _move", ID_DRAG, PLACETEXT_RIGHT);
	gad = g->GDrag = CreateGadget(CHECKBOX_KIND, gad, &ng,
	                              GTCB_Checked, g->Work.Drag, GT_Underscore, '_', TAG_DONE);
	Place(&ng, offx + MARGIN + PAD, offy + r2, CHECKW, rowh, "Solid s_ize", ID_SIZE, PLACETEXT_RIGHT);
	gad = g->GSize = CreateGadget(CHECKBOX_KIND, gad, &ng,
	                              GTCB_Checked, g->Work.Size, GT_Underscore, '_', TAG_DONE);
	Place(&ng, offx + MARGIN + PAD, offy + r3, CHECKW, rowh, "Size _brake", ID_BRAKE, PLACETEXT_RIGHT);
	gad = g->GBrake = CreateGadget(CHECKBOX_KIND, gad, &ng,
	                               GTCB_Checked, g->Work.Brake, GT_Underscore, '_', TAG_DONE);

	Place(&ng, offx + xSlider, offy + r4, sliderW, rowh, "Threshold", ID_SLACK, PLACETEXT_LEFT);
	gad = g->GSlack = CreateGadget(SLIDER_KIND, gad, &ng,
	                               GTSL_Min, SLACK_MIN, GTSL_Max, SLACK_MAX, GTSL_Level, g->Work.Slack,
	                               GTSL_LevelFormat, (ULONG)"%ld", GTSL_MaxLevelLen, 2,
	                               GTSL_LevelPlace, PLACETEXT_RIGHT,
	                               GA_RelVerify, TRUE, GA_Immediate, TRUE,
	                               GA_Disabled, !g->Work.Brake, TAG_DONE);
	Place(&ng, offx + xSlider, offy + r5, sliderW, rowh, "Max wait", ID_WAIT, PLACETEXT_LEFT);
	gad = g->GWait = CreateGadget(SLIDER_KIND, gad, &ng,
	                              GTSL_Min, WAIT_MIN, GTSL_Max, WAIT_MAX, GTSL_Level, g->Work.Wait,
	                              GTSL_LevelFormat, (ULONG)"%ld", GTSL_MaxLevelLen, 2,
	                              GTSL_LevelPlace, PLACETEXT_RIGHT,
	                              GA_RelVerify, TRUE, GA_Immediate, TRUE,
	                              GA_Disabled, !g->Work.Brake, TAG_DONE);

	Place(&ng, offx + MARGIN, offy + statusY, frameW, rowh, NULL, ID_STATUS, 0);
	gad = g->GStatus = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)"", GTTX_Border, TRUE, TAG_DONE);

	Place(&ng, offx + MARGIN, offy + buttonsY, bw, rowh, "_Save", ID_SAVE, PLACETEXT_IN);
	gad = CreateGadget(BUTTON_KIND, gad, &ng, GT_Underscore, '_', TAG_DONE);
	Place(&ng, offx + MARGIN + (frameW - bw) / 2, offy + buttonsY, bw, rowh, "_Use", ID_USE, PLACETEXT_IN);
	gad = CreateGadget(BUTTON_KIND, gad, &ng, GT_Underscore, '_', TAG_DONE);
	Place(&ng, offx + MARGIN + frameW - bw, offy + buttonsY, bw, rowh, "_Cancel", ID_CANCEL, PLACETEXT_IN);
	gad = CreateGadget(BUTTON_KIND, gad, &ng, GT_Underscore, '_', TAG_DONE);
	if (!gad) goto fail;		/* a failed CreateGadget returns NULL and the chain stops there */

	winW = innerW + offx + scr->WBorRight;
	winH = innerH + offy + scr->WBorBottom;
	g->FrameX = offx + MARGIN;
	g->FrameY = offy + MARGIN;
	g->FrameW = frameW;
	g->FrameH = frameH;

	g->Win = OpenWindowTags(NULL,
	                        WA_Left, g->HavePos ? g->LastX : (scr->Width - winW) / 2,
	                        WA_Top, g->HavePos ? g->LastY : (scr->Height - winH) / 2,
	                        WA_InnerWidth, innerW,
	                        WA_InnerHeight, innerH,
	                        WA_Title, (ULONG)"SolidWindow",
	                        WA_PubScreen, (ULONG)scr,
	                        WA_Gadgets, (ULONG)g->GList,
	                        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY |
	                                  CHECKBOXIDCMP | SLIDERIDCMP | BUTTONIDCMP,
	                        WA_CloseGadget, TRUE,
	                        WA_DragBar, TRUE,
	                        WA_DepthGadget, TRUE,
	                        WA_Activate, TRUE,
	                        WA_SmartRefresh, TRUE,
	                        WA_AutoAdjust, TRUE,		/* never wider or lower than the screen */
	                        TAG_DONE);
	if (!g->Win) goto fail;

	UnlockPubScreen(NULL, scr);
	GT_RefreshWindow(g->Win, NULL);
	DrawBevelBox(g->Win->RPort, g->FrameX, g->FrameY, g->FrameW, g->FrameH,
	             GT_VisualInfo, (ULONG)g->VI, GTBB_Recessed, TRUE, TAG_DONE);
	return TRUE;

fail:
	if (g->GList) FreeGadgets(g->GList);
	if (g->VI) FreeVisualInfo(g->VI);
	g->GList = NULL;
	g->VI = NULL;
	UnlockPubScreen(NULL, scr);
	return FALSE;
}

/* GuiClose ====================================================================== */

void GuiClose(struct Gui *g)
{
	struct IntuiMessage *msg;

	if (!g->Win) return;
	while ((msg = GT_GetIMsg(g->Win->UserPort))) GT_ReplyIMsg(msg);
	g->LastX = g->Win->LeftEdge;		/* the next opening is where the user left it */
	g->LastY = g->Win->TopEdge;
	g->HavePos = TRUE;
	CloseWindow(g->Win);
	g->Win = NULL;
	FreeGadgets(g->GList);
	FreeVisualInfo(g->VI);
	g->GList = NULL;
	g->VI = NULL;
}

ULONG GuiSignal(const struct Gui *g)
{
	return g->Win ? 1UL << g->Win->UserPort->mp_SigBit : 0;
}

/* GuiHandle ===================================================================== */

static void DrawFrame(struct Gui *g)
{
	DrawBevelBox(g->Win->RPort, g->FrameX, g->FrameY, g->FrameW, g->FrameH,
	             GT_VisualInfo, (ULONG)g->VI, GTBB_Recessed, TRUE, TAG_DONE);
}

static void Status(struct Gui *g, const char *text)
{
	GT_SetGadgetAttrs(g->GStatus, g->Win, NULL, GTTX_Text, (ULONG)text, TAG_DONE);
}

/* The brake's two sliders mean nothing while the brake is off. */

static void ShowBrake(struct Gui *g)
{
	GT_SetGadgetAttrs(g->GSlack, g->Win, NULL, GA_Disabled, !g->Work.Brake, TAG_DONE);
	GT_SetGadgetAttrs(g->GWait, g->Win, NULL, GA_Disabled, !g->Work.Brake, TAG_DONE);
}

static int Save(struct Gui *g, struct Cfg *out)
{
	*out = g->Work;
	if (CfgSave(&g->Work)) return GUI_USE;
	Status(g, "Applied, but the icon cannot be written");
	return GUI_KEEP;
}

static int HandleGadget(struct Gui *g, UWORD id, UWORD code, struct Cfg *out)
{
	switch (id)
	{
		case ID_DRAG:   g->Work.Drag = (g->GDrag->Flags & GFLG_SELECTED) != 0; break;
		case ID_SIZE:   g->Work.Size = (g->GSize->Flags & GFLG_SELECTED) != 0; break;
		case ID_BRAKE:
			g->Work.Brake = (g->GBrake->Flags & GFLG_SELECTED) != 0;
			ShowBrake(g);
			break;
		case ID_SLACK:  g->Work.Slack = code; break;
		case ID_WAIT:   g->Work.Wait = code; break;
		case ID_SAVE:   return Save(g, out);
		case ID_USE:    *out = g->Work; return GUI_USE;
		case ID_CANCEL: return GUI_CANCEL;
	}
	return GUI_NONE;
}

/* A shortcut flips a check box the way a click would. */

static void Flip(struct Gui *g, struct Gadget *gad, BOOL *field)
{
	*field = !*field;
	GT_SetGadgetAttrs(gad, g->Win, NULL, GTCB_Checked, *field, TAG_DONE);
}

static int HandleKey(struct Gui *g, UWORD key, struct Cfg *out)
{
	switch (key | 0x20)		/* lower case; the control keys below are not letters */
	{
		case 'm': Flip(g, g->GDrag, &g->Work.Drag); break;
		case 'i': Flip(g, g->GSize, &g->Work.Size); break;
		case 'b': Flip(g, g->GBrake, &g->Work.Brake); ShowBrake(g); break;
		case 's': return Save(g, out);
		case 'u': *out = g->Work; return GUI_USE;
		case 'c': return GUI_CANCEL;
	}
	if (key == 13) { *out = g->Work; return GUI_USE; }	/* Return */
	if (key == 27) return GUI_CANCEL;			/* Esc */
	return GUI_NONE;
}

int GuiHandle(struct Gui *g, struct Cfg *out)
{
	struct IntuiMessage *msg;
	int res = GUI_NONE;

	while (res == GUI_NONE && (msg = GT_GetIMsg(g->Win->UserPort)))
	{
		ULONG cls = msg->Class;
		UWORD code = msg->Code;
		struct Gadget *gad = (struct Gadget *)msg->IAddress;

		GT_ReplyIMsg(msg);		/* msg is gone: only the copies above are used */
		switch (cls)
		{
			case IDCMP_CLOSEWINDOW:
				res = GUI_CANCEL;
				break;
			case IDCMP_REFRESHWINDOW:
				GT_BeginRefresh(g->Win);
				DrawFrame(g);
				GT_EndRefresh(g->Win, TRUE);
				break;
			case IDCMP_GADGETDOWN:
			case IDCMP_MOUSEMOVE:		/* a slider being dragged */
			case IDCMP_GADGETUP:
				res = HandleGadget(g, gad->GadgetID, code, out);
				break;
			case IDCMP_VANILLAKEY:
				res = HandleKey(g, code, out);
				break;
		}
	}
	return res;
}

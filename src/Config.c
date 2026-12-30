/*
 * SolidWindow - tooltypes: loading at the start, saving from the window.
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>

#include <string.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/icon.h>

#include "SolidWindow.h"

#define NAMES 5			/* the tooltypes Save writes: Drag, Size, Brake, Slack, Wait */

static BPTR IconDir;		/* where the program's icon is: not ours, never unlocked */
static char IconName[108];	/* the program's file name; the icon is IconName ".info" */

/* Load ========================================================================== */

static BOOL Has(CONST_STRPTR *tt, CONST_STRPTR name)
{
	return tt && FindToolType(tt, name) != NULL;
}

static WORD Num(CONST_STRPTR *tt, CONST_STRPTR name, WORD def, WORD min, WORD max)
{
	CONST_STRPTR val;
	LONG n;

	if (tt && (val = FindToolType(tt, name)) && StrToLong(val, &n) > 0)
		return n < min ? min : n > max ? max : n;
	return def;
}

static void Remember(BPTR dir, CONST_STRPTR name)
{
	WORD i;

	IconDir = dir;
	for (i = 0; name && name[i] && i < (WORD)sizeof(IconName) - 1; i++) IconName[i] = name[i];
	IconName[i] = '\0';
}

static WORD Clamp(LONG n, WORD min, WORD max)
{
	return n < min ? min : n > max ? max : n;
}

/* Started from Workbench (argc == 0, argv is the WBStartup): the tooltypes of the program's icon. */

static void FromIcon(struct WBStartup *wbs, struct Cfg *c, LONG *pri)
{
	struct DiskObject *dobj;
	BPTR old = CurrentDir(wbs->sm_ArgList[0].wa_Lock);
	CONST_STRPTR *tt = NULL;
	CONST_STRPTR val;
	LONG n;

	Remember(wbs->sm_ArgList[0].wa_Lock, wbs->sm_ArgList[0].wa_Name);
	dobj = GetDiskObject(wbs->sm_ArgList[0].wa_Name);
	CurrentDir(old);
	if (dobj) tt = (CONST_STRPTR *)dobj->do_ToolTypes;

	c->Drag  = Has(tt, TT_DRAG);
	c->Size  = Has(tt, TT_SIZE);
	c->Brake = Has(tt, TT_BRAKE);
	c->Slack = Num(tt, TT_SLACK, SLACK_DEF, SLACK_MIN, SLACK_MAX);
	c->Wait  = Num(tt, TT_WAIT, WAIT_DEF, WAIT_MIN, WAIT_MAX);
	if (tt && (val = FindToolType(tt, TT_PRI)) && StrToLong(val, &n) > 0) *pri = n;

	if (dobj) FreeDiskObject(dobj);
}

/* Started from a Shell: the command line, as the system's commodities do (ReadArgs). */

static BOOL FromShell(struct Cfg *c, LONG *pri)
{
	LONG opts[OPT_COUNT];
	struct RDArgs *rda;
	char buf[108];

	memset(opts, 0, sizeof(opts));
	if (!(rda = ReadArgs(TEMPLATE, opts, NULL)))
	{
		PrintFault(IoErr(), BROKER_NAME);
		return FALSE;
	}
	c->Drag  = opts[OPT_DRAG] != 0;
	c->Size  = opts[OPT_SIZE] != 0;
	c->Brake = opts[OPT_BRAKE] != 0;
	if (opts[OPT_SLACK]) c->Slack = Clamp(*(LONG *)opts[OPT_SLACK], SLACK_MIN, SLACK_MAX);
	if (opts[OPT_WAIT])  c->Wait  = Clamp(*(LONG *)opts[OPT_WAIT], WAIT_MIN, WAIT_MAX);
	if (opts[OPT_PRI])   *pri = *(LONG *)opts[OPT_PRI];
	FreeArgs(rda);

	/* Save needs the program's own icon, which the command line says nothing about */
	if (GetProgramName(buf, sizeof(buf))) Remember(GetProgramDir(), FilePart(buf));
	return TRUE;
}

BOOL CfgLoad(int argc, char **argv, struct Cfg *c, LONG *pri)
{
	c->Drag = c->Size = c->Brake = FALSE;
	c->Slack = SLACK_DEF;
	c->Wait = WAIT_DEF;
	*pri = 0;

	if (argc == 0)
	{
		FromIcon((struct WBStartup *)argv, c, pri);
		return TRUE;
	}
	return FromShell(c, pri);
}

/* Save ========================================================================== */

/* Which of our tooltypes is this entry? "NAME", "(NAME)" or "NAME=value": -1 for none. */

static char Up(char ch)
{
	return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}

static LONG Which(CONST_STRPTR e, const char *const *names)
{
	LONG k;

	if (*e == '(') e++;
	for (k = 0; k < NAMES; k++)
	{
		const char *a = e, *b = names[k];

		while (*b && Up(*a) == *b) { a++; b++; }	/* the names are upper case */
		if (!*b && (*a == '\0' || *a == '=' || *a == ')')) return k;
	}
	return -1;
}

static void Fmt(char *dst, const char *name, BOOL on)
{
	if (!on) *dst++ = '(';
	while ((*dst = *name++)) dst++;
	if (!on) { *dst++ = ')'; *dst = '\0'; }
}

static void FmtNum(char *dst, const char *name, WORD v)	/* v: 0..99 */
{
	while ((*dst = *name++)) dst++;
	*dst++ = '=';
	if (v >= 10) *dst++ = '0' + v / 10;
	*dst++ = '0' + v % 10;
	*dst = '\0';
}

BOOL CfgSave(const struct Cfg *c)
{
	static const char *const names[NAMES] = { TT_DRAG, TT_SIZE, TT_BRAKE, TT_SLACK, TT_WAIT };
	char text[NAMES][24];
	BOOL placed[NAMES] = { FALSE, FALSE, FALSE, FALSE, FALSE };
	struct DiskObject *dobj;
	STRPTR *oldtt, *newtt;
	BOOL ok = FALSE;
	BPTR old;
	LONG n = 0, m = 0, k;

	if (!IconDir || !IconName[0]) return FALSE;

	Fmt(text[0], TT_DRAG, c->Drag);
	Fmt(text[1], TT_SIZE, c->Size);
	Fmt(text[2], TT_BRAKE, c->Brake);
	FmtNum(text[3], TT_SLACK, c->Slack);
	FmtNum(text[4], TT_WAIT, c->Wait);

	old = CurrentDir(IconDir);
	if (!(dobj = GetDiskObject(IconName)))
	{
		/* no icon yet: start from the system's default tool icon */
		if ((dobj = GetDefDiskObject(WBTOOL))) dobj->do_StackSize = 8192;
	}
	if (dobj)
	{
		oldtt = dobj->do_ToolTypes;
		if (oldtt) while (oldtt[n]) n++;

		if ((newtt = AllocVec((n + NAMES + 1) * sizeof(STRPTR), MEMF_CLEAR)))
		{
			/* our entries stay where they were, the others are kept as they are */
			for (k = 0; k < n; k++)
			{
				LONG w = Which(oldtt[k], names);

				if (w < 0) newtt[m++] = oldtt[k];
				else if (!placed[w]) { newtt[m++] = text[w]; placed[w] = TRUE; }
			}
			for (k = 0; k < NAMES; k++)
				if (!placed[k]) newtt[m++] = text[k];
			newtt[m] = NULL;

			dobj->do_ToolTypes = newtt;
			ok = PutDiskObject(IconName, dobj) != 0;
			dobj->do_ToolTypes = oldtt;		/* so that FreeDiskObject frees what is its own */
			FreeVec(newtt);
		}
		FreeDiskObject(dobj);
	}
	CurrentDir(old);
	return ok;
}

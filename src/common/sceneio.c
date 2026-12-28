#ifndef lint
static const char RCSid[] = "$Id: sceneio.c,v 2.5 2011/09/22 02:15:56 greg Exp $";
#endif
/*
 *  Portable, binary Radiance i/o routines.
 *
 *  Called from octree and mesh i/o routines.
 */

#include "copyright.h"
#include "standard.h"
#include "octree.h"
#include "object.h"
#include "otypes.h"

#include "binary_input.h"

/* Type tables describe every type known to the writer, even when a file
 * contains only ordinary RGB primitives. Defer diagnostics until actual use.
 * This table is local to a read, including nested object notifications. */
struct type_table {
    OBJECT first;
    int count;
    short code[128];
    char name[128][64];
};

static int nx_count(FILE *fp)
{
    int value=getint(2,fp);
    if(value<0 || feof(fp))error(USER,"invalid parameter count in binary scene");
    return value;
}

static int
getobj(				/* get next object */
	FILE	*fp,
	int	objsiz,
	const struct type_table *types
)
{
	char  sbuf[MAXSTR];
	int  obj;
	int  i;
	long  m;
	OBJREC	 *objp;

	i = getint(1, fp);
	if (feof(fp)) error(USER,"missing object list terminator");
    if (i == -1) return(OVOID);
    if (i < 0 || i >= types->count)
        error(USER,"invalid binary scene type index");
    if (types->code[i] < 0) {
        snprintf(errmsg,512,"scene uses unsupported object type \"%s\"",types->name[i]);
        error(USER,errmsg);
    }
	if ((obj = newobject()) == OVOID)
		error(SYSTEM, "out of object space");
	objp = objptr(obj);
	objp->otype=types->code[i];
    if ((m=getint(objsiz,fp))!=OVOID) {
        if (m<0 || m>=obj-types->first)
            error(USER,"invalid binary scene modifier");
        m+=types->first;
    }
	objp->omod = m;
	objp->oname = savqstr(NX_WORD(sbuf, fp));
	if ((objp->oargs.nsargs = nx_count(fp)) > 0) {
		objp->oargs.sarg = (char **)malloc
				(objp->oargs.nsargs*sizeof(char *));
		if (objp->oargs.sarg == NULL)
			goto memerr;
		for (i = 0; i < objp->oargs.nsargs; i++)
			objp->oargs.sarg[i] = savestr(NX_WORD(sbuf, fp));
	} else
		objp->oargs.sarg = NULL;
#ifdef	IARGS
	if ((objp->oargs.niargs = nx_count(fp)) > 0) {
		objp->oargs.iarg = (long *)malloc
				(objp->oargs.niargs*sizeof(long));
		if (objp->oargs.iarg == NULL)
			goto memerr;
		for (i = 0; i < objp->oargs.niargs; i++)
			objp->oargs.iarg[i] = getint(4, fp);
	} else
		objp->oargs.iarg = NULL;
#endif
	if ((objp->oargs.nfargs = nx_count(fp)) > 0) {
		objp->oargs.farg = (RREAL *)malloc
				(objp->oargs.nfargs*sizeof(RREAL));
		if (objp->oargs.farg == NULL)
			goto memerr;
		for (i = 0; i < objp->oargs.nfargs; i++)
			objp->oargs.farg[i] = getflt(fp);
	} else
		objp->oargs.farg = NULL;
	if (feof(fp))
		error(SYSTEM, "unexpected EOF in getobj");
						/* initialize */
	objp->os = NULL;
						/* insert */
	insertobject(obj);
	return(obj);
memerr:
	error(SYSTEM, "out of memory in getobj");
	return 0; /* pro forma return */
}


void
readscene(				/* read binary scene description */
	FILE	*fp,
	int	objsiz
)
{
    struct type_table types;
    char word[64];
    types.first=nobjects;
    types.count=0;
    while (*NX_WORD(word,fp)) {
        int i=types.count++;
        if(i>=128)error(USER,"too many object type names in binary scene");
        types.code[i]=otype(word);
        strcpy(types.name[i],word);
    }
    while (getobj(fp,objsiz,&types)!=OVOID)
        ;
}


static void
putobj(				/* write out object */
	OBJREC  *o,
	FILE	*fp
)
{
	int  i;

	if (o == NULL) {		/* terminator */
		putint(-1L, 1, fp);
		return;
	}
	putint((long)o->otype, 1, fp);
	putint((long)o->omod, sizeof(OBJECT), fp);
	putstr(o->oname, fp);
	putint((long)o->oargs.nsargs, 2, fp);
	for (i = 0; i < o->oargs.nsargs; i++)
		putstr(o->oargs.sarg[i], fp);
#ifdef  IARGS
	putint((long)o->oargs.niargs, 2, fp);
	for (i = 0; i < o->oargs.niargs; i++)
		putint((long)o->oargs.iarg[i], 4, fp);
#endif
	putint((long)o->oargs.nfargs, 2, fp);
	for (i = 0; i < o->oargs.nfargs; i++)
		putflt(o->oargs.farg[i], fp);
}


void
writescene(				/* write binary scene description */
	int	firstobj,
	int	nobjs,
	FILE	*fp
)
{
	int	i;
					/* write out type list */
	for (i = 0; i < NUMOTYPE; i++)
		putstr(ofun[i].funame, fp);
	putstr("", fp);
					/* write objects */
	for (i = firstobj; i < firstobj+nobjs; i++)
		putobj(objptr(i), fp);
	putobj(NULL, fp);		/* terminator */
	if (ferror(fp))
		error(SYSTEM, "write error in writescene");
}

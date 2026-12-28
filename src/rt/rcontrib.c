#ifndef lint
static const char RCSid[] = "$Id: rcontrib.c,v 2.35 2019/04/07 16:39:39 greg Exp $";
#endif
/*
 * Accumulate ray contributions for a set of materials
 * Initialization and calculation routines
 */

#include "copyright.h"

#include "rcontrib.h"
#include "scene.h"
#include "otypes.h"
#include "source.h"

char	*shm_boundary = NULL;		/* boundary of shared memory */

CUBE	thescene;			/* our scene */
OBJECT	nsceneobjs;			/* number of objects in our scene */

int	dimlist[MAXDIM];		/* sampling dimensions */
int	ndims = 0;			/* number of sampling dimensions */
int	samplendx = 0;			/* index for this sample */

void	(*trace)() = NULL;		/* trace call (NULL before rcinit) */

int	do_irrad = 0;			/* compute irradiance? */

int	rand_samp = 1;			/* pure Monte Carlo sampling? */

double	dstrsrc = 0.9;			/* square source distribution */
double	shadthresh = 0.;		/* shadow threshold */
double	shadcert = .75;			/* shadow certainty */
int	directrelay = 3;		/* number of source relays */
int	vspretest = 512;		/* virtual source pretest density */
int	directvis = 1;			/* sources visible? */
double	srcsizerat = .2;		/* maximum ratio source size/dist. */

COLOR	cextinction = BLKCOLOR;		/* global extinction coefficient */
COLOR	salbedo = BLKCOLOR;		/* global scattering albedo */
double	seccg = 0.;			/* global scattering eccentricity */
double	ssampdist = 0.;			/* scatter sampling distance */

double	specthresh = .02;		/* specular sampling threshold */
double	specjitter = 1.;		/* specular sampling jitter */

int	backvis = 1;			/* back face visibility */

int	maxdepth = -10;			/* maximum recursion depth */
double	minweight = 2e-3;		/* minimum ray weight */

char	*ambfile = NULL;		/* ambient file name */
COLOR	ambval = BLKCOLOR;		/* ambient value */
int	ambvwt = 0;			/* initial weight for ambient value */
double	ambacc = 0.;			/* ambient accuracy */
int	ambres = 256;			/* ambient resolution */
int	ambdiv = 350;			/* ambient divisions */
int	ambssamp = 0;			/* ambient super-samples */
int	ambounce = 1;			/* ambient bounces */
char	*amblist[AMBLLEN+1];		/* ambient include/exclude list */
int	ambincl = -1;			/* include == 1, exclude == 0 */

int	account;			/* current accumulation count */
RNUMBER	raysleft;			/* number of rays left to trace */
long	waitflush;			/* how long until next flush */

RNUMBER	lastray = 0;			/* last ray number sent */
RNUMBER	lastdone = 0;			/* last ray output */

static void	trace_contrib(RAY *r);	/* our trace callback */

static void mcfree(void *p) { epfree((*(MODCONT *)p).binv); free(p); }

LUTAB	modconttab = LU_SINIT(NULL,mcfree);	/* modifier lookup table */

#ifdef ACCELERAD
#define EXPECTED_RAY_COUNT	32

/* from optix_radiance.c */
extern void contribOptix(const size_t width, const size_t height, const size_t ray_count, const unsigned int imm_irrad, const unsigned int lim_dist, const unsigned int contrib, const unsigned int bins, double* rays, LUTAB *modifiers);

static unsigned int total_bins = 0;	/* total number of contribution bins */

char *calfilename = NULL;			/* name of the most recently read cal file */
#endif

/************************** INITIALIZATION ROUTINES ***********************/

char *
formstr(				/* return format identifier */
	int  f
)
{
	switch (f) {
	case 'a': return("ascii");
	case 'f': return("float");
	case 'd': return("double");
	case 'c': return(COLRFMT);
	}
	return("unknown");
}


/* Add modifier to our list to track */
MODCONT *
addmodifier(char *modn, char *outf, char *prms, char *binv, int bincnt)
{
	LUENT	*lep = lu_find(&modconttab,modn);
	MODCONT	*mp;
	EPNODE	*ebinv;
	int	i;
	
	if (lep->data != NULL) {
		sprintf(errmsg, "duplicate modifier '%s'", modn);
		error(USER, errmsg);
	}
	if (nmods >= MAXMODLIST) {
		sprintf(errmsg, "too many modifiers (%d limit)", MAXMODLIST);
		error(INTERNAL, errmsg);
	}
	if (!strcmp(modn, VOIDID)) {
		sprintf(errmsg, "cannot track '%s' modifier", VOIDID);
		error(USER, errmsg);
	}
	modname[nmods++] = modn;	/* XXX assumes static string */
	lep->key = modn;		/* XXX assumes static string */
	if (binv == NULL)
		binv = "0";		/* use single bin if unspecified */
	ebinv = eparse(binv);
	if (ebinv->type == NUM) {	/* check value if constant */
		bincnt = (int)(evalue(ebinv) + 1.5);
		if (bincnt != 1) {
			sprintf(errmsg, "illegal non-zero constant for bin (%s)",
					binv);
			error(USER, errmsg);
		}
	} else if (bincnt <= 0) {
		sprintf(errmsg,
			"unspecified or illegal bin count for modifier '%s'",
				modn);
		error(USER, errmsg);
	}
					/* initialize results holder */
	if (use_optix && (bincnt>2000000 || total_bins>2000000u-(unsigned)bincnt))error(USER,"too many GPU contribution bins");
	mp = (MODCONT *)malloc(sizeof(MODCONT)+sizeof(DCOLOR)*(bincnt-1));
	if (mp == NULL)
		error(SYSTEM, "out of memory in addmodifier");
	mp->outspec = outf;		/* XXX assumes static string */
	mp->modname = modn;		/* XXX assumes static string */
	mp->params = prms;		/* XXX assumes static string */
	mp->binv = ebinv;
	mp->bin0 = 0;
	mp->nbins = bincnt;
#ifdef ACCELERAD
	mp->nx_expr=binv;
	mp->start_bin = total_bins;
	total_bins += bincnt;
	mp->file = calfilename;
#endif
	memset(mp->cbin, 0, sizeof(DCOLOR)*bincnt);
					/* figure out starting bin */
	if(!nx_prepare_only){
	while (!getostream(mp->outspec, mp->modname, mp->bin0, 1))
		mp->bin0++;
					/* allocate other output streams */
	for (i = 0; ++i < mp->nbins; )
		getostream(mp->outspec, mp->modname, mp->bin0+i, 1);
	}
	lep->data = (char *)mp;
	return(mp);
}


/* Add modifiers from a file list */
void
addmodfile(char *fname, char *outf, char *prms, char *binv, int bincnt)
{
	char	*mname[MAXMODLIST];
	int	i;
					/* find the file & store strings */
	i = wordfile(mname, MAXMODLIST, getpath(fname, getrlibpath(), R_OK));
	if (i < 0) {
		sprintf(errmsg, "cannot find modifier file '%s'", fname);
		error(SYSTEM, errmsg);
	}
	if (i >= MAXMODLIST-1) {
		sprintf(errmsg, "too many modifiers (%d limit) in file '%s'",
				MAXMODLIST-1, fname);
		error(INTERNAL, errmsg);
	}
	for (i = 0; mname[i]; i++)	/* add each one */
		addmodifier(mname[i], outf, prms, binv, bincnt);
}


void
quit(			/* quit program */
	int  code
)
{
	if (nchild > 0)		/* close children if any */
		end_children(code != 0);
	exit(code);
}


/* Initialize our process(es) */
static void
rcinit(void)
{
	int	i;

	if (nproc > MAXPROCESS)
		sprintf(errmsg, "too many processes requested -- reducing to %d",
				nproc = MAXPROCESS);
	if (nproc > 1) {
#ifdef ACCELERAD
		if (use_optix) /* Don't allow multiple processes to access the graphics card. */
			error(USER, "multiprocessing incompatible with GPU implementation");
#endif
		preload_objs();		/* preload auxiliary data */
					/* set shared memory boundary */
		shm_boundary = strcpy((char *)malloc(16), "SHM_BOUNDARY");
	}
	trace = trace_contrib;		/* set up trace call-back */
	for (i = 0; i < nsources; i++)	/* tracing to sources as well */
		source[i].sflags |= SFOLLOW;
	if (yres > 0) {			/* set up flushing & ray counts */
		if (xres > 0)
			raysleft = (RNUMBER)xres*yres;
		else
			raysleft = yres;
	} else
		raysleft = 0;
	if ((account = accumulate) > 1)
		raysleft *= accumulate;
	waitflush = (yres > 0) & (xres > 1) ? 0 : xres;

	if (nproc > 1 && in_rchild())	/* forked child? */
		return;			/* return to main processing loop */

    /* The native host restores the output stream and input position for
     * either backend before the first GPU batch is allocated. */
	if (recover) {			/* recover previous output? */
		if (accumulate <= 0)
			reload_output();
		else
			recover_output();
	}
	if (nproc == 1)			/* single process? */
		return;
					/* else run appropriate controller */
	if (accumulate <= 0)
		feeder_loop();
	else
		parental_loop();
	quit(0);			/* parent musn't return! */
}

/************************** MAIN CALCULATION PROCESS ***********************/

/* Our trace call to sum contributions */
static void
trace_contrib(RAY *r)
{
	MODCONT	*mp;
	double	bval;
	int	bn;
	RREAL	contr[3];

	if (r->ro == NULL || r->ro->omod == OVOID)
		return;
						/* shadow ray not on source? */
	if (r->rsrc >= 0 && source[r->rsrc].so != r->ro)
		return;

	mp = (MODCONT *)lu_find(&modconttab,objptr(r->ro->omod)->oname)->data;

	if (mp == NULL)				/* not in our list? */
		return;

	worldfunc(RCCONTEXT, r);		/* else set context */
	set_eparams((char *)mp->params);
	if ((bval = evalue(mp->binv)) <= -.5)	/* and get bin number */
		return;				/* silently ignore negatives */
	if ((bn = (int)(bval + .5)) >= mp->nbins) {
		sprintf(errmsg, "bad bin number (%d ignored)", bn);
		error(WARNING, errmsg);
		return;
	}
	raycontrib(contr, r, PRIMARY);		/* compute coefficient */
	if (contrib)
		multcolor(contr, r->rcol);	/* -> contribution */
	addcolor(mp->cbin[bn], contr);
}


/* Evaluate irradiance contributions */
static void
eval_irrad(FVECT org, FVECT dir)
{
	RAY	thisray;

	VSUM(thisray.rorg, org, dir, 1.1e-4);
	thisray.rdir[0] = -dir[0];
	thisray.rdir[1] = -dir[1];
	thisray.rdir[2] = -dir[2];
	thisray.rmax = 0.0;
	rayorigin(&thisray, PRIMARY, NULL, NULL);
					/* pretend we hit surface */
	thisray.rxt = thisray.rot = 1e-5;
	thisray.rod = 1.0;
	VCOPY(thisray.ron, dir);
	VSUM(thisray.rop, org, dir, 1e-4);
	samplendx++;			/* compute result */
	(*ofun[Lamb.otype].funp)(&Lamb, &thisray);
}


/* Evaluate radiance contributions */
static void
eval_rad(FVECT org, FVECT dir, double dmax)
{
	RAY	thisray;
					/* set up ray */
	VCOPY(thisray.rorg, org);
	VCOPY(thisray.rdir, dir);
	thisray.rmax = dmax;
	rayorigin(&thisray, PRIMARY, NULL, NULL);
	samplendx++;			/* call ray evaluation */
	rayvalue(&thisray);
}


/* Accumulate and/or output ray contributions (child or only process) */
#ifdef ACCELERAD
void
#else
static void
#endif
done_contrib(void)
{
	MODCONT	*mp;
	int	i;

	if (account <= 0 || --account)
		return;			/* not time yet */

	for (i = 0; i < nmods; i++) {	/* output records & clear */
		mp = (MODCONT *)lu_find(&modconttab,modname[i])->data;
		mod_output(mp);
		memset(mp->cbin, 0, sizeof(DCOLOR)*mp->nbins);
	}
	end_record();			/* end lines & flush if time */

	account = accumulate;		/* reset accumulation counter */
}


/* Principal calculation loop (called by main) */
void
rcontrib(void)
{
	static int	ignore_warning_given = 0;
	FVECT		orig, direc;
	double		d;
#ifdef ACCELERAD
	size_t ray_count, ray_capacity;
	RREAL *ray_cache;
#endif
					/* initialize (& fork more of us) */
	rcinit();
					/* load rays from stdin & process */
#ifdef getc_unlocked
	flockfile(stdin);		/* avoid mutex overhead */
#endif
#ifdef ACCELERAD
	if (use_optix) {

        ray_capacity=nx_limit(total_bins);
        if(raysleft && raysleft<ray_capacity)ray_capacity=raysleft;
        ray_cache=calloc(6*ray_capacity,sizeof(RREAL));
        if(!ray_cache)error(SYSTEM,"out of memory staging ray batch");
        ray_count=0;
        while(getvec(orig)==0 && getvec(direc)==0){
            int dummy=DOT(direc,direc)==0;
            if(dummy && !accumulate)continue;
            VCOPY(ray_cache+6*ray_count,orig);
            VCOPY(ray_cache+6*ray_count+3,direc);
            ray_count++;
            int flush=(dummy && (!yres || xres<=1)) || (!yres && xres==1);
            if(ray_count==ray_capacity || flush){
                contribOptix(ray_count,1,ray_count,imm_irrad,lim_dist,contrib,total_bins,ray_cache,&modconttab);
                ray_count=0;
            }
            if(raysleft && !--raysleft)break;
        }
        if(ray_count)contribOptix(ray_count,1,ray_count,imm_irrad,lim_dist,contrib,total_bins,ray_cache,&modconttab);
        nx_stop();
		free(ray_cache);
	}
	else
#endif
	while (getvec(orig) == 0 && getvec(direc) == 0) {
		d = normalize(direc);
		if (nchild != -1 && (d == 0.0) & (accumulate == 0)) {
			if (!ignore_warning_given++)
				error(WARNING,
				"dummy ray(s) ignored during accumulation\n");
			continue;
		}
		if (lastray+1 < lastray)
			lastray = lastdone = 0;
		++lastray;
		if (d == 0.0) {				/* zero ==> flush */
			if ((yres <= 0) | (xres <= 1))
				waitflush = 1;		/* flush after */
			if (nchild == -1)
				account = 1;
		} else if (imm_irrad) {			/* else compute */
			eval_irrad(orig, direc);
		} else {
			eval_rad(orig, direc, lim_dist ? d : 0.0);
		}
		done_contrib();		/* accumulate/output */
		++lastdone;
		if (raysleft && !--raysleft)
			break;		/* preemptive EOI */
	}
	if (nchild != -1 && (accumulate <= 0) | (account < accumulate)) {
		if (account < accumulate) {
			error(WARNING, "partial accumulation in final record");
			accumulate -= account;
		}
		account = 1;		/* output accumulated totals */
		done_contrib();
	}
	lu_done(&ofiletab);		/* close output files */
	if (raysleft)
		error(USER, "unexpected EOF on input");
}

static float nx_var(char *name,float value){
    return vardefined(name)?(float)varvalue(name):value;
}
static void nx_basis(NxModifier *entry, MODCONT *mp){
    NxBin *b=&entry->bin;
    const char *e=mp->nx_expr;
    entry->name=mp->modname;entry->first=mp->start_bin;b->count=mp->nbins;
    if(mp->binv->type==NUM){b->kind=NX_CONSTANT;return;}
    set_eparams((char*)mp->params);
    b->normal.x=nx_var("rNx",0);b->normal.y=nx_var("rNy",0);b->normal.z=nx_var("rNz",-1);
    b->up.x=nx_var("Ux",0);b->up.y=nx_var("Uy",1);b->up.z=nx_var("Uz",0);
    b->rhs=nx_var("RHS",1)<0?-1:1;
    int n=0;
    if(!strcmp(e,"rbin")){
        b->kind=mp->file&&!strcmp(mp->file,"reinhartb")?NX_REINHARTB:NX_REINHART;
        b->dim=(int)nx_var("MF",1);
    }else if(!strcmp(e,"scbin")){
        b->kind=NX_SHIRLEY;b->dim=(int)nx_var("SCdim",1);
    }else if(!strcmp(e,"tbin")){
        b->kind=NX_TREGENZA;
    }else if(sscanf(e,"if(-Dx*%f-Dy*%f-Dz*%f,0,-1)%n",&b->normal.x,&b->normal.y,&b->normal.z,&n)==3&&n>0&&!e[n]){
        b->kind=NX_UNIFORM;
    }else if(!strncmp(e,"kbin",4)||!strncmp(e,"khbin",5)||!strncmp(e,"kqbin",5)){
        b->kind=e[1]=='h'?NX_KLEMS_HALF:e[1]=='q'?NX_KLEMS_QUARTER:NX_KLEMS_FULL;
        if(mp->binv->type==FUNC){
            EPNODE *child=mp->binv->v.kid;
            float a[6];int i=0;
            while((child=child->sibling)!=NULL&&i<6)a[i++]=(float)evalue(child);
            if(child||i!=6)error(USER,"Klems bin requires normal and up vector");
            b->normal.x=a[0];b->normal.y=a[1];b->normal.z=a[2];
            b->up.x=a[3];b->up.y=a[4];b->up.z=a[5];
        }else{
            memset(&b->normal,0,sizeof(NxVec));memset(&b->up,0,sizeof(NxVec));b->up.z=1;
            switch(e[strlen(e)-1]){
            case 'N':b->normal.y=-1;break;
            case 'E':b->normal.x=-1;break;
            case 'S':b->normal.y=1;break;
            case 'W':b->normal.x=1;break;
            case 'D':b->normal.z=-1;b->up.y=1;b->up.z=0;break;
            default:error(USER,"unknown Klems orientation");
            }
        }
    }else{
        b->kind=NX_FORMULA;
        entry->expression=mp->binv;entry->parameters=mp->params;
    }
    if((b->kind==NX_REINHART||b->kind==NX_REINHARTB||b->kind==NX_SHIRLEY)
       &&(b->dim<1||b->dim>4096))error(USER,"invalid bin dimension");
}
static int nx_initialized;
static void nx_init_bins(void){
    if(nx_initialized)return;
    NxModifier *mods=calloc(nmods,sizeof(NxModifier));
    if(!mods)error(SYSTEM,"modifier allocation failed");
    for(int j=0;j<nmods;j++)nx_basis(&mods[j],(MODCONT*)lu_find(&modconttab,modname[j])->data);
    NxRequest request={mods,nmods,total_bins,contrib,imm_irrad,0};
    nx_setup(&request);
    if(recover&&!nx_prepare_only&&lastdone&&nx_offset(lastdone))error(USER,"cannot resume GPU sample sequence");
    free(mods);nx_initialized=1;
}
void nx_prepare_contrib(void){nx_init_bins();nx_stop();}

void contribOptix(size_t width,size_t height,size_t count,unsigned immediate,unsigned lim,unsigned values,
                  unsigned bins,double *rays,LUTAB *modifiers) {
    nx_init_bins();
    NxRay *in=calloc(count,sizeof(NxRay));NxOutput *out=calloc(count,sizeof(NxOutput));
    NxRGB *rgb=calloc(count*bins,sizeof(NxRGB));
    if(!in||!out||!rgb)error(SYSTEM,"GPU contribution batch allocation");
    for(size_t i=0;i<count;i++){
        RREAL *o=rays+6*i,*d=o+3;
        double mag=normalize(d);
        if(!mag)continue;
        in[i].valid=1;
        if(immediate){VSUM(o,o,d,1.e-4);}
        in[i].origin=nx_vec(o);in[i].dir=nx_vec(d);
        in[i].limit=lim&&!immediate?(float)mag:0;
    }
    nx_process(in,out,rgb,(unsigned)count);
    for(size_t i=0;i<count;i++){
        ++lastray;
        if(!in[i].valid && (yres<=0||xres<=1))waitflush=1;
        for(int j=0;j<nmods;j++){
            MODCONT *mp=(MODCONT*)lu_find(modifiers,modname[j])->data;
            for(int k=0;k<mp->nbins;k++){
                NxRGB c=rgb[i*bins+mp->start_bin+k];
                mp->cbin[k][0]+=c.x;mp->cbin[k][1]+=c.y;mp->cbin[k][2]+=c.z;
            }
        }
        done_contrib();++lastdone;
    }
    free(rgb);free(out);free(in);
}

#ifndef lint
static const char	RCSid[] = "$Id: duphead.c,v 2.7 2003/10/22 02:06:35 greg Exp $";
#endif
/*
 * Duplicate header on stdout.
 *
 * Externals declared in ray.h
 */

#include "copyright.h"

#include  "platform.h"
#include  "standard.h"
#include  "paths.h"
#include <windows.h>
#include <io.h>


int  headismine = 1;		/* true if header file belongs to me */

/* A delete-on-close temporary file also works in read-only scene folders.
 * stdout is a duplicate of the descriptor until the first frame is opened. */
static FILE *headfp;
void headclean(void){
    if(headfp){fclose(headfp);headfp=NULL;}
}
void openheader(void){
    wchar_t dir[MAX_PATH],name[MAX_PATH];DWORD n=GetTempPathW(MAX_PATH,dir);
    if(!n||n>=MAX_PATH||!GetTempFileNameW(dir,L"adh",0,name))
        error(SYSTEM,"cannot reserve a temporary header");
    headfp=_wfopen(name,L"w+bTD");
    if(!headfp){DeleteFileW(name);error(SYSTEM,"cannot open temporary header");}
    atexit(headclean);
    if(fflush(stdout)||_dup2(_fileno(headfp),1))error(SYSTEM,"cannot save header");
    SET_FD_BINARY(1);
}
void dupheader(void){
    if(!headfp||fseek(headfp,0,SEEK_SET))error(SYSTEM,"cannot rewind image header");
    int c;
    while((c=getc(headfp))!=EOF)if(putchar(c)==EOF)error(SYSTEM,"cannot write image header");
    if(ferror(headfp))error(SYSTEM,"cannot read image header");
}

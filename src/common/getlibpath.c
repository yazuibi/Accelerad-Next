#ifndef lint
static const char	RCSid[] = "$Id: getlibpath.c,v 2.6 2013/12/19 16:38:12 greg Exp $";
#endif
/*
 * Return Radiance library search path
 *
 *  External symbols declared in rtio.h
 */

#include "copyright.h"

#include <stdio.h>

#include "rtio.h"
#include "paths.h"
#ifdef _WIN32
#include <windows.h>
#endif

char *
getrlibpath()
{
    static char *libpath;
    if (!libpath) {
#ifdef _WIN32
        char module[32768];
        const char *extra=getenv(ULIBVAR);
        DWORD len=GetModuleFileNameA(NULL,module,sizeof(module));
        if (len && len<sizeof(module)) {
            char *slash=strrchr(module,'\\');
            if(slash)*slash='\0';
            size_t size=strlen(module)+(extra?strlen(extra):0)+32;
            libpath=malloc(size);
            if(libpath) {
                sprintf(libpath,".;%s\\..\\lib%s%s",module,extra?";":"",extra?extra:"");
                return libpath;
            }
        }
#endif
        libpath=getenv(ULIBVAR);
        if(!libpath)libpath=DEFPATH;
    }
    return libpath;
}

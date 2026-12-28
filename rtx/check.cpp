#include "nx_api.h"
#include <cstdio>
int main(int argc,char**argv) {
    int rc=nx_arguments(&argc,argv);
    if(rc>=0)return rc;
    if(argc!=1||nx_prepare_only||nx_dump_only){
        fputs("Usage: accelerad_gpu [--device N] [--devices | --check | --check-all]\n",stderr);return 2;
    }
    return nx_diagnostics(2);
}

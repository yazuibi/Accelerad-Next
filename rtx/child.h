#pragma once
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
int nx_child(char *const argv[], FILE *output);
FILE* nx_feed(char *const argv[]);
FILE* nx_popen(const char *command,const char *mode);
int nx_pclose(FILE* stream);
#ifdef __cplusplus
}
#endif

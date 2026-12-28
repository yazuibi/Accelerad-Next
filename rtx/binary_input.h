/* Read names from frozen .oct and .rtm inputs without truncating them.
 * The caller supplies its actual buffer. A truncated name could turn into a
 * different material, library file or object name, so fail on long fields. */
#ifndef NX_BINARY_INPUT_H
#define NX_BINARY_INPUT_H
static inline char *nx_read_word(char *dest, size_t capacity, FILE *fp)
{
    size_t i=0;
    while (i<capacity) {
        int c=getc(fp);
        if (c==EOF) {
            error(USER,"truncated string in binary scene");
            return NULL;
        }
        dest[i++]=(char)c;
        if (!c) return dest;
    }
    error(USER,"string too long in binary scene");
    return NULL;
}
#define NX_WORD(dest,fp) nx_read_word((dest),sizeof(dest),(fp))
#endif

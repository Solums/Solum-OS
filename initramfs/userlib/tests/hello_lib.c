/* hello_lib.c — test program using libsolum (the full C library). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    printf("Hello from libsolum!\n");
    printf("argc = %d\n", argc);
    for (int i = 0; i < argc; i++)
        printf("  argv[%d] = %s\n", i, argv[i]);

    /* Test malloc. */
    char *p = malloc(128);
    if (p) {
        strcpy(p, "dynamic string");
        printf("malloc test: %s\n", p);
        free(p);
    }

    /* Test string functions. */
    printf("strlen(\"hello\") = %zu\n", strlen("hello"));
    printf("strcmp(\"abc\",\"abc\") = %d\n", strcmp("abc", "abc"));
    printf("strcmp(\"abc\",\"abd\") = %d\n", strcmp("abc", "abd"));

    /* Test formatted output. */
    printf("int: %d, hex: %x, string: %s, char: %c\n",
           42, 0xDEAD, "test", 'Z');

    /* Test getcwd. */
    char cwd[256];
    if (getcwd(cwd, sizeof(cwd)))
        printf("cwd: %s\n", cwd);

    return 0;
}

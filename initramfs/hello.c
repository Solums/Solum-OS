/* hello.c — test program for tcc on Solum OS.
 * Compile on Solum OS with:  tcc hello.c -o hello
 * Run with:                   ./hello  (or: hello)
 */
#include <stdio.h>

int main(int argc, char **argv) {
    printf("Hello, World!\n");
    printf("argc = %d\n", argc);
    for (int i = 0; i < argc; i++)
        printf("  argv[%d] = %s\n", i, argv[i]);
    return 0;
}

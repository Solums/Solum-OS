/* clear — clear the screen. */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    puts_("\x1b[2J\x1b[H");
    flush_();
    return 0;
}

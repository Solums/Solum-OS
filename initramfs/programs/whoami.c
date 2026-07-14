/* whoami - print current user (always "root" for now) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    puts_("root\n");
    flush_();
    return 0;
}

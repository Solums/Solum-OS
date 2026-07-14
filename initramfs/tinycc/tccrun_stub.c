/* tccrun_stub.c — stubs for tccrun functions we excluded. */
int tcc_run(void *s, int argc, char **argv) { (void)s; (void)argc; (void)argv; return -1; }
void tcc_run_free(void *s) { (void)s; }

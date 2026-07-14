/* crti.c — C runtime init stub.
 *
 * On Solum OS, the .init/.fini sections are not used (no dynamic
 * linker). This file is an empty stub that tcc links before the
 * user's code. It provides the _init and _fini symbols that tcc
 * expects. */
void _init(void) {}
void _fini(void) {}

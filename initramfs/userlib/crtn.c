/* crtn.c — C runtime fini stub.
 *
 * On Solum OS, the .init/.fini sections are not used (no dynamic
 * linker). This file is an empty stub that tcc links after the
 * user's code. It provides the return-from-_init/_fini code that
 * tcc expects. In our case it's just empty. */

/* dlfcn.c — dynamic linking stubs (Solum OS has no dynamic linker). */
void *dlopen(const char *filename, int flag) { (void)filename; (void)flag; return (void*)0; }
char *dlerror(void) { return "dynamic linking not supported"; }
void *dlsym(void *handle, const char *symbol) { (void)handle; (void)symbol; return (void*)0; }
int dlclose(void *handle) { (void)handle; return 0; }

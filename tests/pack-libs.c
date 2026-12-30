#include <dlfcn.h>
#include <stdio.h>

static int load(const char *file, const char *symbol)
{
    void *lib = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    if (lib && dlsym(lib, symbol))
        return 0;
    fprintf(stderr, "MAX-K05: %s (%s): %s\n", file, symbol, dlerror());
    return 1;
}

int main(void)
{
    return load("/app/lib/libnetlink-stub.so", "bind") ||
           load("/app/lib/libfontenc.so.1", "FontEncFind") ||
           load("/app/lib/libXmu.so.6", "XmuCompareISOLatin1") ||
           load("/app/lib/libXaw.so.7", "XawInitializeWidgetSet") ||
           load("/app/lib/libXRes.so.1", "XResQueryVersion") ||
           load("/app/lib/libkrb5.so.3", "krb5_init_context") ||
           load("/app/lib/libgssapi_krb5.so.2", "gss_release_buffer");
}

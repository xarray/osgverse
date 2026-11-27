// ObjectWrapper bootstrap library: osgdb_serializers_bim.
//
// osgDB::ObjectWrapperManager::findWrapper() loads "osgdb_serializers_<namespace>"
// on demand when a file references an unknown wrapper class. A .osgt/.osgb that
// contains bim::ModelInfoObject (and friends) can therefore only be read in a
// fresh process if the wrappers are registered while the library is loaded -
// constructing ReaderWriterBIM is not guaranteed to happen in that case (the
// reader is only created when a BIM format is actually read).
//
// The static object below registers the wrappers from
// bim_reader/src/core/Serializers.cpp at library load time. Keep the file name
// `osgdb_serializers_bim` in sync with the `bim::` class namespace.
#include <bim/BimSerializers.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{

// Keep this library mapped until process exit: the ObjectWrappers it registers
// are owned by osgDB::Registry and destroyed during static teardown, after OSG
// has already released its plugin handles (see ReaderWriterBIM.cpp).
void pinCurrentSharedLibrary(const void* symbol)
{
#if defined(_WIN32)
    HMODULE module = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)symbol, &module);
#else
    Dl_info info;
    if (dladdr(symbol, &info) && info.dli_fname)
    {
        void* handle = dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
        (void)handle;
    }
    (void)symbol;
#endif
}

struct BimSerializerBootstrap
{
    BimSerializerBootstrap()
    {
        pinCurrentSharedLibrary((const void*)&pinCurrentSharedLibrary);
        bim::registerObjectSerializers();
    }
};

BimSerializerBootstrap s_bimSerializerBootstrap;

} // namespace

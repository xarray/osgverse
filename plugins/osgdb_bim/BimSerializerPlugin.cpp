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

namespace
{

struct BimSerializerBootstrap
{
    BimSerializerBootstrap() { bim::registerObjectSerializers(); }
};

BimSerializerBootstrap s_bimSerializerBootstrap;

} // namespace

#ifndef VALDRADA_GLTF_H
#define VALDRADA_GLTF_H

// Valdrada-specific glTF vertex attribute handling: vehicle _WHEEL/_LAMP and
// crowd _SLOT/_CLS/_PART tags are decoded into named osg::FloatArray user
// objects, passed to the generic glTF loader through osgDB::Options.

#include <readerwriter/LoadSceneGLTF.h>
#include <osg/Array>
#include <osg/Geometry>
#include <osg/Notify>
#include <osg/UserDataContainer>
#include <osgDB/Options>

namespace valdrada
{
    inline bool handleGltfAttribute(osgVerse::LoaderGLTF* loader, osg::Geometry* geom,
                                    const std::string& name, const tinygltf::Primitive&,
                                    const tinygltf::Accessor& accessor)
    {
        const char* tagName = NULL;
        if (name == "_WHEEL") tagName = "WheelIds";
        else if (name == "_LAMP") tagName = "LampRoles";
        else if (name == "_SLOT") tagName = "SlotIds";
        else if (name == "_CLS") tagName = "ClsIds";
        else if (name == "_PART") tagName = "PartIds";
        if (!tagName) return false;

        osg::ref_ptr<osg::FloatArray> tags = new osg::FloatArray;
        if (!loader->readScalarAttribute(accessor, *tags))
        {
            OSG_WARN << "[Valdrada] Unsupported " << name << " attribute" << std::endl;
            return false;
        }
        tags->setName(tagName);
        geom->getOrCreateUserDataContainer()->addUserObject(tags.get());
        return true;
    }

    inline osg::ref_ptr<osgDB::Options> createGltfOptions()
    {
        osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
        options->setPluginData("CustomAttributeFunction", (void*)handleGltfAttribute);
        return options;
    }
}

#endif

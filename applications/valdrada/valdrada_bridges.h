#ifndef VALDRADA_BRIDGES_H
#define VALDRADA_BRIDGES_H

#include <osg/Group>
#include <string>

/** Build all valdrada bridges from the compiled city's bridges.json file.
    The returned group is ready to be added under the scene root; a non-empty
    onlyKey restricts the build to a single bridge for A/B verification. */
osg::Group* createValdradaBridges(const std::string& bridgesFile,
                                  const std::string& onlyKey = std::string());

#endif

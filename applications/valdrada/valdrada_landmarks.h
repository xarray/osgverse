#ifndef VALDRADA_LANDMARKS_H
#define VALDRADA_LANDMARKS_H

#include <osg/Group>
#include <string>

/** Build valdrada landmarks from landmarks.json. If the sibling L6 silhouette
    cache named by the registry is present it is used directly; otherwise the
    function prints the Valdrada data download hint and falls back to
    procedural builders for the landmarks it knows. */
osg::Group* createValdradaLandmarks(const std::string& landmarksFile);

#endif

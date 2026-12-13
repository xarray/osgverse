#ifndef VALDRADA_BRYANTPARK_H
#define VALDRADA_BRYANTPARK_H

#include <osg/Group>
#include <string>

/** Bryant Park (42nd St / Sixth Ave), built from the client's own plan data:
    bryantParkData.js (the 419 mapped trees in the park frame) and the plan
    constants of bryantParkKit.js (lawn, raised fountain plaza, walks, fountain).
    The park frame is the client's affine map from the three NYC Parks corner
    coordinates, so the result lands exactly where the compiled tiles expect it.

    citySrcDir is the client's src/city directory. groundY is the world height of
    the park's walks (the tiles put Midtown at ~3.45 m). Returns NULL when the
    data files are absent. */
osg::Group* createValdradaBryantPark(const std::string& citySrcDir, double groundY = 3.45);

#endif

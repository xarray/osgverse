#ifndef VALDRADA_CPPARK_H
#define VALDRADA_CPPARK_H

#include <osg/Group>
#include <string>

/** Central Park's static scenery, read from the client's baked data:
    cpLandData.js (water bodies, rock outcrops, woods, pitches), cpFloraData.js
    (16k+ trees with species/crown width) and cpReliefData.js (the 14 m 3DEP
    ground grid that also gives every water body its surveyed level).

    citySrcDir is the client's src/city directory. The tiles only contain the
    park as one flat lawn; this adds the lakes, the canopy, the outcrops and the
    park drives, all daylight-lit and shadow-casting. Returns NULL when the data
    files are absent (a hint is printed). */
osg::Group* createValdradaCentralPark(const std::string& citySrcDir,
                                      bool withWater = true, bool withFlora = true,
                                      bool withRocks = true, bool withDrives = true);

#endif

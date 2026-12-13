#ifndef VALDRADA_W125E_H
#define VALDRADA_W125E_H

#include <osg/Group>

/** East 125th Street at Park Avenue (client w125eData.js): the 1897 station
    house under the viaduct, whose masonry ring is measured in that file, and the
    four Lexington Avenue subway entrances (4/5/6) with their stair canopies.

    The tracks, the island platforms and the viaduct itself are the elevated
    layer's business (valdrada_elevated); this adds the buildings the compiled
    city leaves as a plain box. */
osg::Group* createValdradaW125East();

#endif

#ifndef VALDRADA_W125_H
#define VALDRADA_W125_H

#include <osg/Group>
#include <string>

/** West 125th Street between Frederick Douglass and Adam Clayton Powell
    Boulevards: the Apollo Theater's terracotta front, its marquee with the
    reader boards and crest, and the blade sign (city/w125cKit.js apolloParts),
    plus 125th Street's sidewalk vendors - pop-up tents, umbrellas and tables
    - from the client's own list (w125cData.js VENDORS, in the street frame
    that file defines).

    The street frame is read from w125cData.js when the client sources are
    available; APOLLO/FACADE are the measured constants of the same file, ported
    here. Returns NULL when the data file cannot be read. */
osg::Group* createValdradaW125thStreet(const std::string& citySrcDir);

#endif

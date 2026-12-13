#ifndef VALDRADA_PARK_H
#define VALDRADA_PARK_H

#include <osg/Group>
#include <string>

/** Build the static Central Park landmarks: the 15 stone arches, Bow Bridge,
    Gapstow Bridge, Bethesda Fountain and Belvedere Castle.

    `withBethesda` = false leaves the fountain out: the full Bethesda Terrace
    layer (valdrada_bethesda) builds the pool and the Angel itself, in the park's
    own datum, on the pit it digs. */
osg::Group* createValdradaPark(bool withBethesda = true);

#endif

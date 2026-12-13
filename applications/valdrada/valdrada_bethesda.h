#ifndef VALDRADA_BETHESDA_H
#define VALDRADA_BETHESDA_H

#include <osg/Group>

/** Bethesda Terrace (Calvert Vaux and Jacob Wrey Mould, 1859-64) and the Angel
    of the Waters, at the north end of the Mall in Central Park.

    The terrace is sunk 5.79 m below the park (city/cpBethesda.js: the upper
    terrace at the park's level, the lower one 19'0" down, the lake 0.95 m below
    that), so it needs the comped ground edited, not just geometry added:
    registerValdradaBethesdaGround() asks Ctl1GroundFilter to cut the terrace's
    footprint out of the ground sections and to sink the terrain grid inside it,
    exactly as the client's apply() does. Call it before the first tile is read
    (the DatabasePager starts when the viewer runs), then createValdradaBethesda()
    builds the terrace on the pit it opens.

    The plan frame is the client's: C0 the fountain's centre, +a toward the lake,
    +b across the terrace (city/cpBethesdaKit.js: C0, TH, PLAN). */
void registerValdradaBethesdaGround();
osg::Group* createValdradaBethesda();

#endif

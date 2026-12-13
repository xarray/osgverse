#ifndef VALDRADA_TSQUARE_H
#define VALDRADA_TSQUARE_H

#include <osg/Group>

/** Times Square, the Broadway bowtie between 42nd and 47th St: the pedestrian
    plaza's dark precast pavers, its granite benches, bollards and the
    Alliance's red cafe sets, the TKTS booth under its 27 red glass steps in
    Duffy Square, and the street pieces along the plaza (red kiosks, food
    carts, poster cubes, compactor bins, street kiosks and the 42nd St subway
    canopy).

    The compiled tiles still draw the plaza as an asphalt avenue with lane
    paint; the paving here covers that asphalt, and the carriageways that cut
    across the bowtie (Seventh Avenue and the cross streets) are left open.

    Everything is derived from the global road graph: the named non-vehicular
    Broadway ribbons are the plaza, the drivable records are the carriageways
    that interrupt it. The graph only fills up as the DatabasePager streams the
    tiles in, so call this once the square's tiles are resident; it returns NULL
    while no plaza ribbon is known. */
osg::Group* createValdradaTimesSquare();

#endif

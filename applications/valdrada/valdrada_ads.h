#ifndef VALDRADA_ADS_H
#define VALDRADA_ADS_H

#include <osg/Group>
#include <string>

/** Times Square's billboard district: a 2048 x 2048 atlas of sixteen invented
    ads (city/billboards.js + adArt.js - no real brand appears) painted with
    osgVerse::Drawer2D, and the panels hung on the compiled frontages that look
    onto the Square.

    The frontages come from Ctl1BuildingCollector: the tiles stream in as the
    DatabasePager runs, so the layer is rebuilt whenever the collected record
    set grows (see ValdradaBillboardsHandler in valdrada_main.cpp). Panels use
    the atlas as both the diffuse and the emissive map, so a board reads as a
    print by day and as a light source after dark, exactly like the client's.

    fontFile is a TrueType font for the wordmarks; dumpFile, when not empty,
    saves the atlas as a PNG for inspection. maxPanels <= 0 disables the layer. */
osg::Group* createValdradaBillboards(const std::string& fontFile,
                                     const std::string& dumpFile, int maxPanels = 28);

/** The atlas itself, built on first use and shared afterwards: any layer can put
    a cell on a surface (the theatre marquees and shop fascias do). */
osg::Image* valdradaAdsImage(const std::string& fontFile);

#endif
